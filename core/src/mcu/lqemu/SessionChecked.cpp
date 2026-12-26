// SPDX-License-Identifier: GPL-3.0-or-later
#include "session/SimulationSession.hpp"
#include "mcu/McuComponent.hpp"
#include "CheckedCpuScheduler.hpp"
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <thread>
#include <unordered_set>
namespace lasecsimul::session {
RuntimeLaunchIdentity SimulationSession::loadCheckedMcuFirmware(uint32_t index,mcu::CheckedFirmware image) {
    if(image.serviceBinding)throw std::invalid_argument("shared service bindings must use the group loader");
    RuntimeLaunchIdentity identity{};
    // Pointer lookup and backend mutation are serialized with the worker;
    // McuComponent supplies its lifetime/property lock during setup.
    auto load=[this,index,&identity,image=std::move(image)]() mutable {
        auto* instance=index<m_componentInstances.size()?m_componentInstances[index].get():nullptr;
        auto* component=dynamic_cast<mcu::McuComponent*>(instance);
        if(!component)throw std::runtime_error("loadCheckedMcuFirmware: component is not an MCU");
        if(!m_scheduler.isRunning() || !m_runtimeState.executionActive || !m_runtimeState.sessionExecutionId)throw std::runtime_error("checked firmware requires an active execution");
        identity={m_runtimeState.sessionExecutionId,component->runtimeInstanceId(),component->reserveLaunchGeneration()};
        component->loadCheckedFirmware(std::move(image));
    };
    if(m_scheduler.isCurrentThreadWorker())throw std::runtime_error("loadCheckedMcuFirmware requires an external caller; owner callbacks use the component directly outside its lock");
    m_scheduler.submitOwnerTask(std::move(load)).get();
    return identity;
}
RuntimeLaunchIdentity SimulationSession::loadCheckedMcuFirmwareFile(uint32_t index,const mcu::CheckedFirmwareFile& file) {
    auto owned=file;owned.managedMemory=true;
    return loadCheckedMcuFirmware(index,mcu::loadCheckedFirmwareFile(owned));
}
std::vector<RuntimeLaunchIdentity> SimulationSession::loadCheckedMcuFirmwareFileGroup(const std::vector<mcu::CheckedMcuFileLaunch>& files) {
    if(files.empty() || files.size()>2)throw std::invalid_argument("checked service group needs one or two MCUs");
    std::vector<mcu::CheckedMcuLaunch> launches;launches.reserve(files.size());
    for(const auto& entry:files){auto owned=entry.file;owned.managedMemory=true;
        launches.push_back({entry.componentIndex,mcu::loadCheckedFirmwareFile(owned)});}
    return loadCheckedMcuFirmwareGroup(std::move(launches));
}
std::vector<RuntimeLaunchIdentity> SimulationSession::loadCheckedMcuFirmwareGroup(std::vector<mcu::CheckedMcuLaunch> launches) {
    if(launches.empty() || launches.size()>2)throw std::invalid_argument("checked service group needs one or two MCUs");
    if(m_scheduler.isCurrentThreadWorker())throw std::runtime_error("checked service group load requires an external caller");
    std::vector<RuntimeLaunchIdentity> identities;
    m_scheduler.submitOwnerTask([this,launches=std::move(launches),&identities]() mutable {
        if(!m_scheduler.isRunning() || !m_runtimeState.executionActive || !m_runtimeState.sessionExecutionId)throw std::runtime_error("checked service requires an active execution");
        std::unordered_set<uint32_t> unique;std::vector<mcu::McuComponent*> components;std::vector<uint32_t> indices;
        std::vector<mcu::lqemu::CheckedCpuService::Core> profiles;
        const auto library=std::filesystem::absolute(launches[0].image.library).lexically_normal();
        for(const auto& launch:launches){
            if(launch.image.serviceBinding || !unique.insert(launch.componentIndex).second)throw std::invalid_argument("duplicate MCU or caller-supplied checked binding");
            auto* component=launch.componentIndex<m_componentInstances.size()?dynamic_cast<mcu::McuComponent*>(m_componentInstances[launch.componentIndex].get()):nullptr;
            if(!component)throw std::invalid_argument("checked service member is not an MCU");
            const bool requiresClock=component->validateCheckedFirmware(launch.image,true,launches.size()==1);
            if(std::filesystem::absolute(launch.image.library).lexically_normal()!=library)throw std::invalid_argument("checked group libraries differ");
            components.push_back(component);indices.push_back(launch.componentIndex);profiles.push_back({launch.image.model,launch.image.descriptor,requiresClock});
        }
        if(!m_checkedCpuService){
            m_checkedCpuService=std::make_shared<mcu::lqemu::CheckedCpuService>(library,std::move(profiles));m_checkedServiceComponents=indices;
            try {
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);int status;
            while((status=m_checkedCpuService->start())==-EAGAIN){if(std::chrono::steady_clock::now()>deadline)throw std::runtime_error("checked service startup timed out");std::this_thread::sleep_for(std::chrono::milliseconds(1));}
            if(status)throw std::runtime_error("checked service startup refused: "+std::to_string(status));
            }catch(...){
                // A capability refusal before create has no native runtime.
                // A partial native start remains owned for quarantine/cleanup.
                if(m_checkedCpuService->closed()){m_checkedCpuService.reset();m_checkedServiceComponents.clear();}
                throw;
            }
        }else {
            if(m_checkedCpuService->closed())throw std::runtime_error("checked service is terminal after execution shutdown");
            if(indices!=m_checkedServiceComponents)throw std::invalid_argument("checked service plan needs the same MCU order");
            for(uint32_t i=0;i<launches.size();++i)if(!m_checkedCpuService->acceptsCore(i,launches[i].image.library,launches[i].image.model,launches[i].image.descriptor))throw std::invalid_argument("checked service profile changed");
        }
        std::shared_ptr<const mcu::lqemu::CheckedCpuScheduler::ServiceEpoch> epoch;
        try{epoch=mcu::lqemu::CheckedCpuScheduler::serviceEpoch(m_scheduler,m_checkedCpuService);}
        catch(...){const auto failure=std::current_exception();closeCheckedMcuService();std::rethrow_exception(failure);}
        try {
            for(uint32_t i=0;i<launches.size();++i){
                auto& launch=launches[i];launch.image.serviceBinding=std::make_shared<const mcu::lqemu::CheckedServiceBinding>(mcu::lqemu::CheckedServiceBinding{epoch,i});
                identities.push_back({m_runtimeState.sessionExecutionId,components[i]->runtimeInstanceId(),components[i]->reserveLaunchGeneration()});
                components[i]->loadCheckedFirmware(std::move(launch.image));
            }
        }catch(...){
            const auto failure=std::current_exception();std::string retirement;
            for(auto* component:components)try{component->stopFirmware();}catch(const std::exception& error){retirement+=std::string(error.what())+";";}
            if(!retirement.empty())throw std::runtime_error("checked group startup retirement failed: "+retirement);
            std::rethrow_exception(failure);
        }
    }).get();
    return identities;
}
void SimulationSession::closeCheckedMcuService() {
    if(!m_checkedCpuService || m_checkedCpuService->closed())return;
    if(!m_scheduler.isCurrentThreadWorker())throw std::runtime_error("checked service shutdown needs its Scheduler owner");
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    for(;;){const int status=m_checkedCpuService->close();if(!status)return;
        if((status!=-EAGAIN && status!=-EBUSY) || std::chrono::steady_clock::now()>deadline)throw std::runtime_error("checked service shutdown refused: "+std::to_string(status));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));}
}
bool SimulationSession::hasLiveCheckedMcuService() const {
    return m_checkedCpuService && !m_checkedCpuService->closed();
}
void SimulationSession::shutdown() {
    if(m_shutdownComplete)return;
    stopSimulation();
    if(hasLiveCheckedMcuService()){
        if(!m_scheduler.hasOwnerWorker())throw std::runtime_error("checked service final shutdown lost its owner");
        if(m_scheduler.isCurrentThreadWorker())closeCheckedMcuService();
        else m_scheduler.submitOwnerTask([this]{closeCheckedMcuService();}).get();
    }
    m_scheduler.stop();m_shutdownComplete=true;
}
SimulationSession::~SimulationSession() {
    try{shutdown();}catch(const std::exception& error){std::fprintf(stderr,"SimulationSession shutdown failed: %s\n",error.what());}
    catch(...){std::fprintf(stderr,"SimulationSession shutdown failed\n");}
    // Join even if shutdown was completed from an owner task. Detach callbacks
    // before member destruction: CommandQueue is destroyed before Scheduler.
    try{m_scheduler.stop();}catch(...){std::fprintf(stderr,"SimulationSession owner join failed\n");}
    m_scheduler.setCommandDrainCallback({});m_scheduler.setCommandPendingCallback({});m_scheduler.setBeforeExecutionCallback({});
}
}
