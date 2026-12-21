// SPDX-License-Identifier: GPL-3.0-or-later
#include "session/SimulationSession.hpp"
#include "mcu/McuComponent.hpp"
namespace lasecsimul::session {
RuntimeLaunchIdentity SimulationSession::loadCheckedMcuFirmware(uint32_t index,mcu::CheckedFirmware image) {
    RuntimeLaunchIdentity identity{};
    // Pointer lookup and backend mutation are serialized with the worker;
    // McuComponent supplies its lifetime/property lock during setup.
    auto load=[this,index,&identity,image=std::move(image)]() mutable {
        auto* instance=index<m_componentInstances.size()?m_componentInstances[index].get():nullptr;
        auto* component=dynamic_cast<mcu::McuComponent*>(instance);
        if(!component)throw std::runtime_error("loadCheckedMcuFirmware: component is not an MCU");
        if(!m_runtimeState.executionActive || !m_runtimeState.sessionExecutionId)throw std::runtime_error("checked firmware requires an active execution");
        identity={m_runtimeState.sessionExecutionId,component->runtimeInstanceId(),component->reserveLaunchGeneration()};
        component->loadCheckedFirmware(std::move(image));
    };
    if(m_scheduler.isCurrentThreadWorker())throw std::runtime_error("loadCheckedMcuFirmware requires an external caller; owner callbacks use the component directly outside its lock");
    m_scheduler.submitOwnerTask(std::move(load)).get();
    return identity;
}
RuntimeLaunchIdentity SimulationSession::loadCheckedMcuFirmwareFile(uint32_t index,const mcu::CheckedFirmwareFile& file) {
    return loadCheckedMcuFirmware(index,mcu::loadCheckedFirmwareFile(file));
}
}
