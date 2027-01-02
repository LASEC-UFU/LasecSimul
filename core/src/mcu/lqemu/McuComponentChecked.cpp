// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/McuComponent.hpp"
#include "CheckedCpuScheduler.hpp"
#include "CheckedIrqSource.hpp"
#include "CheckedIrqAcceptance.hpp"
#include "CheckedClockSource.hpp"
#include "CheckedEpochSource.hpp"
#include "CheckedTimedModule.hpp"
#include "CheckedSubwordModule.hpp"
#include "CheckedAcceptedInputs.hpp"
#include "CheckedPeripheralAccess.hpp"
#include "CheckedMemorySource.hpp"
#include "mcu/CheckedMemoryStorage.hpp"
#include <algorithm>
#include "CheckedFirmwareProfile.hpp"
#include "lqemu/chip_cpu.h"
#include <cerrno>
#include <chrono>
#include <thread>
#include <unordered_map>
namespace lasecsimul::mcu {
static lqemu::CheckedClockSource* checkedClockSource(IMcuAdapter* adapter){
    auto* source=dynamic_cast<lqemu::CheckedClockSource*>(adapter);return source && source->requiresCheckedClock()?source:nullptr;
}
class McuComponent::CheckedRuntime final : public CheckedMcuRuntime {
    McuComponent& m_owner;CheckedFirmware m_image;
    lqemu::CheckedIrqSource* m_irqSource;
    lqemu::CheckedIrqAcceptance* m_irqAcceptance;
    lqemu::CheckedClockSource* m_clockSource;
    lqemu::CheckedEpochSource* m_epochSource;
    lqemu::CheckedAcceptedInputs* m_inputs;
    lqemu::CheckedPeripheralAccess* m_peripherals;
    simulation::AcceptedAccessView m_acceptedAccess;
    std::shared_ptr<simulation::InputDomain::Producer> m_inputSource;
    bool m_peripheralsBound=false;
    lqemu::CheckedMemorySource* m_memory;
    std::shared_ptr<simulation::InputDomain::Producer> m_memoryInput;
    // Controller readiness cannot certify other storage holders. Only an
    // entirely managed image can publish this separate ownership condition.
    std::shared_ptr<simulation::InputDomain::Producer> m_memoryOwnershipInput;
    bool m_memoryGuarded=false;
    std::vector<std::shared_ptr<CheckedMemoryStorage>> m_ownedStorage;
    bool m_allMemoryManaged=false;
    std::exception_ptr m_inputFailure;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_failed{false};
    bool m_reading=false;
    std::vector<std::pair<unsigned,bool>> m_readIrqs;
    std::vector<std::pair<unsigned,bool>> m_sleepIrqs;
    std::unordered_map<QemuModule*,std::unordered_map<uint32_t,double>> m_idleVoltages;
    bool m_idleInputChanged=false;
    mutable std::mutex m_logMutex;std::string m_log;
    std::unique_ptr<lqemu::CheckedCpuScheduler> m_driver;
    std::unique_ptr<lqemu::CheckedCpuScheduler> makeDriver(lqemu::CheckedCpuScheduler::Board board,lqemu::CheckedCpuScheduler::Stopped stopped) {
        board.componentIndex=m_owner.m_componentIndex;
        if(m_image.serviceBinding){
            const auto& binding=*m_image.serviceBinding;
            if(!binding.accepts(m_image.library,m_image.model,m_image.descriptor))throw std::invalid_argument("checked service profile does not match firmware");
            return std::make_unique<lqemu::CheckedCpuScheduler>(m_owner.m_scheduler,binding.epoch,binding.core,std::move(board),std::move(stopped),true);
        }
        return std::make_unique<lqemu::CheckedCpuScheduler>(m_owner.m_scheduler,m_image.library,m_image.model,m_image.descriptor,std::move(board),std::move(stopped),4096,lqemu::CheckedCpuScheduler::Inputs::Continuous,true);
    }
    void append(std::string message) {std::lock_guard lock(m_logMutex);m_log+=std::move(message)+"\n";}
    void publishPosition(uint64_t position) {
        const uint64_t origin=m_owner.m_qemuTimeOriginNs.load(std::memory_order_relaxed);
        m_owner.m_checkedVirtualTimeNs.store(position-std::min(position,origin),std::memory_order_release);
    }
    void afterIo(uint64_t at) {
        if(m_clockSource){
            std::optional<lqemu::CheckedClockSource::Request> request;
            {std::lock_guard lock(m_owner.m_callbackState->mutex);request=m_clockSource->prepareClock(at);}
            if(request){
                int status=0;
                try{if(request->nativeChange)status=m_driver->setFrequency(request->hz);}
                catch(...){std::lock_guard lock(m_owner.m_callbackState->mutex);m_clockSource->finishClock(request->token,false);throw;}
                {std::lock_guard lock(m_owner.m_callbackState->mutex);m_clockSource->finishClock(request->token,status==0);}
                if(status)throw std::runtime_error("checked RCC clock transaction refused: "+std::to_string(status));
                // A staged clock/gate/status commit can assert an IRQ after
                // this sleeping CPU already planned its next idle check.
                // Admit that input now, rather than at the bookkeeping limit.
                if(m_driver->defersInputIrq())m_driver->wakeForInput();
            }
        }
        // Read-side IRQ changes precede pin refresh/wakeups, which may create
        // newer IRQ levels of their own at this same accepted instant.
        for(const auto& [line,level]:m_readIrqs) {
            const int status=m_driver->session().setIrq(line,level);
            if(status)throw std::runtime_error("checked module IRQ failed: "+std::to_string(status));
        }
        m_readIrqs.clear();
        std::vector<DeferredSchedulerCall> deferred;bool changed;
        {
            std::lock_guard lock(m_owner.m_callbackState->mutex);
            changed=m_owner.refreshPinStatesLocked();
            m_owner.scheduleWakeupsForAllModules(at,false,&deferred);
            m_owner.forwardUartFramesLocked(&deferred);
        }
        for(const auto& action:deferred)action();
        if(changed)m_owner.m_scheduler.markDirty(m_owner.m_componentIndex);
    }
public:
    CheckedRuntime(McuComponent& owner,CheckedFirmware image)
        :m_owner(owner),m_image(std::move(image)),m_irqSource(dynamic_cast<lqemu::CheckedIrqSource*>(owner.m_adapter.get())),
         m_irqAcceptance(dynamic_cast<lqemu::CheckedIrqAcceptance*>(owner.m_adapter.get())),
         m_clockSource(checkedClockSource(owner.m_adapter.get())),m_epochSource(dynamic_cast<lqemu::CheckedEpochSource*>(owner.m_adapter.get())),
         m_inputs(dynamic_cast<lqemu::CheckedAcceptedInputs*>(owner.m_adapter.get())),
         m_peripherals(dynamic_cast<lqemu::CheckedPeripheralAccess*>(owner.m_adapter.get())),
         m_acceptedAccess(owner.m_scheduler.acceptedAccessView()),
         m_inputSource(m_inputs?std::make_shared<simulation::InputDomain::Producer>(
             owner.m_scheduler.registerInputProducer(simulation::InputDomain::Kind::AcceptedInputs)):nullptr),
         m_memory(dynamic_cast<lqemu::CheckedMemorySource*>(owner.m_adapter.get())),
         m_memoryInput(m_memory?std::make_shared<simulation::InputDomain::Producer>(
             owner.m_scheduler.registerInputProducer(simulation::InputDomain::Kind::BorrowedMemory)):nullptr),
         m_memoryOwnershipInput(std::make_shared<simulation::InputDomain::Producer>(
             owner.m_scheduler.registerInputProducer(simulation::InputDomain::Kind::BorrowedMemory))),
         m_driver(makeDriver({
            [this](uint32_t address,unsigned size,uint64_t at){
                if(size!=1 && size!=2 && size!=4)throw std::runtime_error("checked MCU requires 8/16/32-bit module reads");
                const uint64_t acceptedNow=m_owner.m_scheduler.nowNs();
                if(at<acceptedNow)throw std::runtime_error("checked MCU read precedes accepted Core time");
                uint32_t value=0;auto commitRead=[this,address,size,at](uint32_t expected){
                    uint32_t actual=0;
                    {
                        std::lock_guard lock(m_owner.m_callbackState->mutex);auto* module=m_owner.findModule(address);
                        if(!module || !module->owns(static_cast<uint64_t>(address)+size-1))throw std::runtime_error("checked MCU read commit has no module");
                        auto* subword=size!=4?dynamic_cast<lqemu::CheckedSubwordModule*>(module):nullptr;
                        m_reading=true;
                        try{
                            if(size!=4){
                                if(!subword || !subword->supportsCheckedWidth(address,size,false))throw std::runtime_error("checked MCU read commit lost subword capability");
                                actual=subword->readCheckedWidth(address,size,at);
                            }else if(auto* timed=dynamic_cast<lqemu::CheckedTimedModule*>(module))actual=static_cast<uint32_t>(timed->readCheckedAt(address,at));
                            else actual=static_cast<uint32_t>(module->readRegister(address));
                        }catch(...){m_reading=false;throw;}
                        m_reading=false;
                    }
                    if(actual!=expected)throw std::runtime_error("checked MCU read preview changed before accepted commit");
                    afterIo(at);
                };
                if(at>acceptedNow){
                    std::lock_guard lock(m_owner.m_callbackState->mutex);auto* module=m_owner.findModule(address);
                    if(!module || !module->owns(static_cast<uint64_t>(address)+size-1))throw std::runtime_error("checked MCU lookahead read has no module");
                    auto* subword=size!=4?dynamic_cast<lqemu::CheckedSubwordModule*>(module):nullptr;
                    if(size!=4){
                        if(!subword || !subword->supportsCheckedWidth(address,size,false))throw std::runtime_error("checked MCU lookahead read has no subword capability");
                        const auto preview=subword->previewCheckedReadWidth(address,size,at);
                        if(!preview)throw std::runtime_error("checked MCU module refused pure lookahead read");
                        value=*preview;
                    }else if(auto* timed=dynamic_cast<lqemu::CheckedTimedModule*>(module)){
                        const auto preview=timed->previewCheckedReadAt(address,at);
                        if(!preview)throw std::runtime_error("checked MCU module refused pure lookahead read");
                        value=static_cast<uint32_t>(*preview);
                    }else throw std::runtime_error("checked MCU module has no pure lookahead read");
                    return lqemu::CheckedCpuScheduler::Read{value,[commitRead,value]{commitRead(value);}};
                }
                {
                    std::lock_guard lock(m_owner.m_callbackState->mutex);auto* module=m_owner.findModule(address);
                    if(!module || !module->owns(static_cast<uint64_t>(address)+size-1))throw std::runtime_error("checked MCU read has no module");
                    auto* subword=size!=4?dynamic_cast<lqemu::CheckedSubwordModule*>(module):nullptr;
                    if(size!=4 && (!subword || !subword->supportsCheckedWidth(address,size,false)))throw std::runtime_error("checked MCU requires settled 32-bit module reads");
                    // FIFO/read-to-clear acts at accepted Core time, with no
                    // lookahead. Its pin/wakeup publication follows this run.
                    m_reading=true;
                    try{auto* timed=dynamic_cast<lqemu::CheckedTimedModule*>(module);value=size!=4?subword->readCheckedWidth(address,size,at):static_cast<uint32_t>(timed?timed->readCheckedAt(address,at):module->readRegister(address));}
                    catch(...){m_reading=false;throw;}
                    m_reading=false;
                }
                return lqemu::CheckedCpuScheduler::Read{value,[this,at]{afterIo(at);}};
            },[this](uint32_t address,uint32_t value,unsigned size,uint64_t at){
                if((size!=1 && size!=2 && size!=4) || m_owner.m_scheduler.nowNs()!=at)throw std::runtime_error("checked MCU requires settled 32-bit module writes");
                {
                    std::lock_guard lock(m_owner.m_callbackState->mutex);auto* module=m_owner.findModule(address);
                    if(!module || !module->owns(static_cast<uint64_t>(address)+size-1))throw std::runtime_error("checked MCU write has no module");
                    auto* subword=size!=4?dynamic_cast<lqemu::CheckedSubwordModule*>(module):nullptr;
                    if(size!=4 && (!subword || !subword->supportsCheckedWidth(address,size,true)))throw std::runtime_error("checked MCU requires settled 32-bit module writes");
                    m_owner.advanceWiresLocked(at,WireMoment::Event);
                    if(size!=4)subword->writeCheckedWidth(address,value,size,at);else module->writeRegisterAt(address,value,at);m_owner.collectSpiWireLocked(*module);
                }
                afterIo(at);
            },[this](uint64_t at){
                if(m_inputFailure)std::rethrow_exception(m_inputFailure);
                for(const auto& [line,level]:m_sleepIrqs){const int status=m_driver->session().setIrq(line,level);
                    if(status)throw std::runtime_error("checked sleeping IRQ publication failed: "+std::to_string(status));}
                m_sleepIrqs.clear();
                if(m_memory){
                    std::vector<lqemu::CheckedMemoryRange> writes;
                    {std::lock_guard lock(m_owner.m_callbackState->mutex);writes=m_memory->takeCheckedMemoryWrites();}
                    for(const auto& r:writes)if(m_driver->session().invalidate(r.address,r.size))
                        throw std::runtime_error("checked peripheral memory invalidation failed");
                }
                if(!m_irqSource)return;
                std::vector<lqemu::CheckedIrqSource::CheckedIrq> changes;
                {std::lock_guard lock(m_owner.m_callbackState->mutex);changes=m_irqSource->sampleCheckedIrqs(at);}
                for(const auto& irq:changes){const int status=m_driver->session().setIrq(irq.line,irq.level);
                    if(status)throw std::runtime_error("checked adapter IRQ failed: "+std::to_string(status));}
            },m_clockSource && m_clockSource->requiresCheckedClock()?std::function<void(uint64_t)>{[this](uint64_t at){afterIo(at);}}:std::function<void(uint64_t)>{},
            m_clockSource && m_clockSource->requiresCheckedClock()?std::function<bool()>{[this]{std::lock_guard lock(m_owner.m_callbackState->mutex);return m_clockSource->clockBoundaryPending();}}:std::function<bool()>{},
            m_irqAcceptance?std::function<void(uint32_t,uint64_t)>{[this](uint32_t line,uint64_t at){
                {std::lock_guard lock(m_owner.m_callbackState->mutex);m_irqAcceptance->acceptCheckedIrq(line,at);}
                afterIo(at);
            }}:std::function<void(uint32_t,uint64_t)>{}
            },[this](const lqemu::CheckedCpuScheduler::Result& result){
                publishPosition(m_driver->positionNs());m_running.store(false,std::memory_order_release);
                m_failed.store(bool(m_inputFailure) || result.status!=0 || (result.hasStop && result.stop==LQ_STOP_FAULT),std::memory_order_release);
                append("checked CPU stopped status="+std::to_string(result.status)+" cycles="+std::to_string(result.cycles)+
                    " windowedBatches="+std::to_string(result.windowedBatches)+
                    " windowedCycles="+std::to_string(result.windowedCycles)+
                    " windowAttempts="+std::to_string(result.windowAttempts)+
                    " windowRefusals="+std::to_string(result.windowRefusals)+
                    " windowMissingKinds="+std::to_string(result.windowMissingKinds)+
                    " ioAdmissionAvailable="+std::to_string(result.ioAdmissionAvailable)+
                    " profiledRunCalls="+std::to_string(result.profiledRunCalls)+
                    " profiledRunNs="+std::to_string(result.profiledRunNanoseconds)+
                    " profiledAdmissionNs="+std::to_string(result.profiledAdmissionNanoseconds));
                if(result.exception){try{std::rethrow_exception(result.exception);}catch(const std::exception& e){append(e.what());}catch(...){append("non-standard callback failure");}}
                const int status=stop();if(status)append("retirement status="+std::to_string(status));
            })) {}
    int start() {
        if(!m_acceptedAccess.available()){
            if(m_inputSource)(void)m_inputSource->invalidate();
            return -EAGAIN;
        }
        int status;
        try{
            const auto origin=m_owner.m_scheduler.nowNs();
            m_ownedStorage.reserve(m_image.memory.size());m_allMemoryManaged=!m_image.memory.empty();
            for(const auto& map:m_image.memory){
                if(!map.managed){m_allMemoryManaged=false;continue;}
                if(std::find(m_ownedStorage.begin(),m_ownedStorage.end(),map.managed)!=m_ownedStorage.end())continue;
                const auto producer=m_memoryOwnershipInput;
                if(!map.managed->bind(this,m_acceptedAccess,[producer]{return producer->invalidate();}))
                    throw std::logic_error("owned memory is already bound or has no accepted owner");
                m_ownedStorage.push_back(map.managed);
            }
            if(m_peripherals){
                const auto producer=m_inputSource;
                std::lock_guard lock(m_owner.m_callbackState->mutex);
                if(!producer || !m_peripherals->bindCheckedPeripheralAccess(m_acceptedAccess,[producer]{return producer->invalidate();}))
                    throw std::logic_error("checked peripheral input guard installation failed");
                m_peripheralsBound=true;
            }
            if(m_epochSource){std::lock_guard lock(m_owner.m_callbackState->mutex);m_epochSource->startCheckedEpoch(origin);}
            if(m_clockSource){std::lock_guard lock(m_owner.m_callbackState->mutex);m_clockSource->startClock(origin);}
            if(m_memory){
                const auto access=m_owner.m_scheduler.acceptedAccessView();
                const auto producer=m_memoryInput;
                // Only the guarded controller can later publish readiness;
                // other storage holders remain independently unknown.
                // It uses only metadata and never enters Scheduler/native locks.
                std::lock_guard lock(m_owner.m_callbackState->mutex);
                m_memoryGuarded=m_memory->setCheckedMemoryAccessGuard([access,producer](bool){
                    if(!producer->invalidate() || !access.available())
                        throw std::logic_error("checked peripheral memory is private or retired");
                });
                std::vector<lqemu::CheckedMemoryRegion> regions;regions.reserve(m_image.memory.size());
                for(const auto& map:m_image.memory){
                    if(map.managed){
                        const auto r=map.managed->nativeView(this,map.managedRegion);
                        regions.push_back({map.base,r.size,map.access,r.host,map.managed});
                    }else if(map.bytes){
                        if(map.owner || map.host || map.size || map.bytes->empty() || map.bytes->size()>UINT32_MAX)throw std::invalid_argument("invalid checked shared byte mapping");
                        regions.push_back({map.base,static_cast<uint32_t>(map.bytes->size()),map.access,map.bytes->data(),map.bytes});
                    }else regions.push_back({map.base,map.size,map.access,map.host,map.owner});
                }
                m_memory->bindCheckedMemory(regions);
            }
            status=m_driver->start([this](lqemu::CheckedCpuSession& cpu){
            if(m_clockSource && m_clockSource->requiresCheckedClock()){
                LqCpuClockState clock{};const int s=cpu.clock(clock);if(s)return s;
                LqChipCpuConfig config{};
                if(!lq_chip_cpu_config(m_image.descriptor.data(),m_image.descriptor.size(),&config) ||
                   !config.reset_hz || clock.frequency_hz!=config.reset_hz)return -EINVAL;
            }
            for(const auto& map:m_image.memory){
                if(map.managed){
                    const auto r=map.managed->nativeView(this,map.managedRegion);
                    const int s=cpu.mapStorage(map.base,r.size,r.host,map.managed,map.access);if(s)return s;continue;
                }
                if(map.bytes && (map.owner || map.host || map.size))return -EINVAL;
                const int s=map.bytes?cpu.map(map.base,map.bytes,map.access):cpu.mapStorage(map.base,map.size,map.host,map.owner,map.access);if(s)return s;
            }
            for(const auto& region:m_owner.m_adapter->memoryRegions()){
                if(region.end<region.start || region.end>UINT32_MAX || region.end-region.start>=UINT32_MAX)return -EINVAL;
                const int s=cpu.mapMmio(static_cast<uint32_t>(region.start),static_cast<uint32_t>(region.end-region.start+1),3);if(s)return s;
            }
            const int reset=cpu.reset(LQ_RESET_POWER);if(reset)return reset;
            // Xtensa GDB register zero is PC; bit zero is an address bit.
            return m_image.entryPoint?cpu.setReg(0,*m_image.entryPoint):0;
        });}catch(...){m_failed.store(true,std::memory_order_release);stop();throw;}
        m_image.memory.clear();
        if(status){m_failed.store(true,std::memory_order_release);stop();return status;}
        m_owner.m_checkedPositionOriginNs.store(m_owner.m_qemuTimeOriginNs.load(std::memory_order_relaxed),std::memory_order_relaxed);
        m_owner.m_checkedPosition.store(m_driver->positionSource(),std::memory_order_release);
        m_running.store(true,std::memory_order_release);append("checked CPU started on Scheduler worker");return 0;
    }
    bool running() const override {return m_running.load(std::memory_order_acquire);}
    bool reusableService() const override {return static_cast<bool>(m_image.serviceBinding);}
    bool independentSessionRetired() const override {
        const auto* profile=dynamic_cast<const lqemu::CheckedFirmwareProfile*>(m_owner.m_adapter.get());
        return !m_image.serviceBinding && profile && profile->independentCheckedSessions() && !running() && m_driver->session().closed();
    }
    bool usesAcceptedInputs() const override {return m_inputs && m_inputs->usesAcceptedInputs();}
    void acceptInputs(uint64_t at) override {
        if(!running() || m_inputFailure)return;
        // A refused observer is not a peripheral fault. Refuse before the
        // catch block can latch a failure or append a public device log.
        if(!m_acceptedAccess.available()){
            if(m_inputSource)(void)m_inputSource->invalidate();
            throw std::logic_error("accepted peripheral inputs are private or retired");
        }
        try{
            if(m_inputs && m_inputs->usesAcceptedInputs() && m_inputs->acceptInputs(at)){
                if(m_owner.refreshPinStatesLocked())
                    m_owner.m_scheduler.dirtySet().insert(m_owner.m_componentIndex);
                m_owner.scheduleWakeupsForAllModules(at,true);
                if(m_driver->defersInputIrq())m_driver->wakeForInput();
            }
            if(std::exchange(m_idleInputChanged,false) && m_driver->defersInputIrq())m_driver->wakeForInput();
            m_owner.m_hasAcceptedCheckedInputs.store(usesAcceptedInputs(),std::memory_order_release);
        }catch(...){
            m_inputFailure=std::current_exception();m_failed.store(true,std::memory_order_release);
            try{std::rethrow_exception(m_inputFailure);}catch(const std::exception& e){append(std::string("checked accepted inputs failed: ")+e.what());}catch(...){append("checked accepted inputs failed");}
            // The next CPU boundary propagates this failure outside Core and
            // component locks. No native call is permitted in stable-step.
        }
    }
    bool failed() const override {return m_failed.load(std::memory_order_acquire);}
    bool publishAcceptedInputWindow(uint64_t at) override {
        if(m_memoryInput)(void)m_memoryInput->invalidate();
        if(m_inputSource)(void)m_inputSource->invalidate();
        if(!m_memoryOwnershipInput->invalidate() || !running() || failed() || m_inputFailure || !m_acceptedAccess.available() ||
           at!=m_owner.m_scheduler.nowNs())return false;
        const uint64_t bound=at>UINT64_MAX-1000000?UINT64_MAX:at+1000000;
        const bool memoryStable=m_ownedStorage.empty() ||
            (m_allMemoryManaged && bound>at &&
             std::all_of(m_ownedStorage.begin(),m_ownedStorage.end(),[this](const auto& storage){return storage->ready(this);}));
        if(memoryStable)(void)m_memoryOwnershipInput->publish(at,bound);
        const bool cpuStable=bound>at && m_driver->publishAcceptedInputWindow(at,bound);
        if(!m_peripherals || !m_peripheralsBound)return false;
        const auto deadline=m_peripherals->checkedPeripheralDeadline(at);
        if(!deadline || *deadline<=at)return false;
        uint64_t stableUntil=std::min(*deadline,bound);
        if(m_inputSource && m_inputs && m_inputs->usesAcceptedInputs()) {
            const auto inputDeadline=m_inputs->acceptedInputsStableUntil(at);
            if(!inputDeadline || *inputDeadline<=at)return false;
            stableUntil=std::min(stableUntil,*inputDeadline);
        }
        if(stableUntil<=at || (m_inputSource && !m_inputSource->publish(at,stableUntil)))return false;
        if(m_memoryInput && m_memoryGuarded && m_memory->checkedMemoryInputReady())
            (void)m_memoryInput->publish(at,stableUntil);
        return cpuStable;
    }
    void noteInputVoltages(QemuModule* module,std::span<const uint32_t> bits,std::span<const double> volts) override {
        if(!m_driver->defersInputIrq())return;
        bool changed=false;auto& saved=m_idleVoltages[module];
        for(size_t i=0;i<bits.size();++i){const auto old=saved.find(bits[i]);
            if(old==saved.end() || old->second!=volts[i]){saved[bits[i]]=volts[i];changed=true;}}
        // A voltage can belong to a trial step which is later rejected.
        // Request its CPU wake only from Session's accepted-input callback.
        if(changed){m_idleInputChanged=true;m_owner.m_hasAcceptedCheckedInputs.store(true,std::memory_order_release);}
    }
    void noteModuleChange() override {if(m_driver->defersInputIrq())m_driver->wakeForInput();}
    uint64_t positionNs() const override {return m_driver->positionNs();}
    int irq(unsigned line,bool level) override {
        if(m_reading){m_readIrqs.emplace_back(line,level);return 0;}
        if(m_driver->defersInputIrq()){m_sleepIrqs.emplace_back(line,level);m_driver->wakeForInput();return 0;}
        return m_driver->session().setIrq(line,level);
    }
    int stop() override {
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);int status;
        do{status=m_driver->abort();if(!status){
            if(m_peripheralsBound){
                std::lock_guard lock(m_owner.m_callbackState->mutex);
                m_peripherals->releaseCheckedPeripheralAccess();m_peripheralsBound=false;
            }
            if(m_memory){std::lock_guard lock(m_owner.m_callbackState->mutex);m_memory->releaseCheckedMemory();m_memoryGuarded=false;}
            for(const auto& storage:m_ownedStorage)storage->release(this);
            m_ownedStorage.clear();m_allMemoryManaged=false;
            {
                std::lock_guard lock(m_owner.m_callbackState->mutex);
                if(m_clockSource && m_clockSource->requiresCheckedClock())m_clockSource->stopClock();
                if(m_epochSource)m_epochSource->stopCheckedEpoch();
                for(auto& wakeup:m_owner.m_moduleWakeups)wakeup.forget();
                for(auto& wakeup:m_owner.m_moduleHardWakeups)wakeup.forget();
                m_owner.m_wakeupsEpoch.reset();
            }
            m_image.memory.clear();publishPosition(m_driver->positionNs());
            m_owner.m_checkedPosition.store({},std::memory_order_release);
            m_running.store(false,std::memory_order_release);return 0;}
            if(status!=-EAGAIN && status!=-EBUSY)return status;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }while(std::chrono::steady_clock::now()<deadline);return status;
    }
    std::string logs() const override {
        std::lock_guard lock(m_logMutex);auto result=m_log;
        const auto profile=m_driver->profileSnapshot();
        result+="checked CPU profile runCalls="+std::to_string(profile.runCalls)+
            " runNs="+std::to_string(profile.runNanoseconds)+
            " admissionNs="+std::to_string(profile.admissionNanoseconds)+
            " zeroUnitRuns="+std::to_string(profile.zeroUnitRuns)+
            " nativeRetries="+std::to_string(profile.nativeRetries)+
            " guestCycles="+std::to_string(profile.guestCycles)+
            " guestInstructions="+std::to_string(profile.guestInstructions)+
            " futureReadReceipts="+std::to_string(profile.futureReadReceipts)+
            " committedFutureReadReceipts="+std::to_string(profile.committedFutureReadReceipts)+
            " windowedBatches="+std::to_string(profile.windowedBatches)+
            " windowedCycles="+std::to_string(profile.windowedCycles)+
            " windowAttempts="+std::to_string(profile.windowAttempts)+
            " windowRefusals="+std::to_string(profile.windowRefusals)+
            " windowEventCaps="+std::to_string(profile.windowEventCaps)+
            " windowRunUntilCaps="+std::to_string(profile.windowRunUntilCaps)+
            " windowStepCaps="+std::to_string(profile.windowStepCaps)+
            " windowPacingCaps="+std::to_string(profile.windowPacingCaps)+
            " windowExactCaps="+std::to_string(profile.windowExactCaps)+
            " windowConsumerCaps="+std::to_string(profile.windowConsumerCaps)+
            " windowProducerCaps="+std::to_string(profile.windowProducerCaps);
        result+=" windowQuietEventCaps="+std::to_string(profile.windowQuietEventCaps);
        result+=" windowEventTimers="+std::to_string(profile.windowEventTimers)+
            " windowEventCallbacks="+std::to_string(profile.windowEventCallbacks)+
            " windowAttributedCallbacks="+std::to_string(profile.windowAttributedCallbacks)+
            " windowScheduleAtCallbacks="+std::to_string(profile.windowScheduleAtCallbacks)+
            " windowScheduleAtInWindowCallbacks="+std::to_string(profile.windowScheduleAtInWindowCallbacks)+
            " windowScheduleEventCallbacks="+std::to_string(profile.windowScheduleEventCallbacks)+
            " windowUnlockedCallbacks="+std::to_string(profile.windowUnlockedCallbacks)+
            " windowComponentCallbacks="+std::to_string(profile.windowComponentCallbacks)+
            " windowHardEvents="+std::to_string(profile.windowHardEvents)+
            " windowSoftEvents="+std::to_string(profile.windowSoftEvents)+
            " windowAfterSettledEvents="+std::to_string(profile.windowAfterSettledEvents)+
            " scheduledCommits="+std::to_string(profile.scheduledCommits)+
            " mmioReadCommits="+std::to_string(profile.mmioReadCommits)+
            " mmioWriteCommits="+std::to_string(profile.mmioWriteCommits)+
            " afterAdvanceCommits="+std::to_string(profile.afterAdvanceCommits)+
            " stagedWriteCommits="+std::to_string(profile.stagedWriteCommits)+
            " stagedWritesAtNextTimer="+std::to_string(profile.stagedWritesAtNextTimer)+
            " stagedWritesWithTimerAtTimestamp="+std::to_string(profile.stagedWritesWithTimerAtTimestamp)+
            " stagedWritesTimerBefore="+std::to_string(profile.stagedWritesTimerBefore)+
            " stagedWritesTimerAfter="+std::to_string(profile.stagedWritesTimerAfter)+
            " stagedWritesTimerWithin100Ns="+std::to_string(profile.stagedWritesTimerWithin100Ns)+
            " stagedWritesTimerWithin1000Ns="+std::to_string(profile.stagedWritesTimerWithin1000Ns)+
            " stagedWriteTimestampGroups="+std::to_string(profile.stagedWriteTimestampGroups)+
            " stagedWritesSharingTimestamp="+std::to_string(profile.stagedWritesSharingTimestamp)+
            " stagedWriteSourceComponent="+std::to_string(profile.stagedWriteSourceComponent)+
            " lastWindowEventComponent="+std::to_string(profile.lastWindowEventComponent)+
            " lastWindowCallbackComponent="+std::to_string(profile.lastWindowCallbackComponent);
        return result;
    }
};
bool McuComponent::validateCheckedFirmware(const CheckedFirmware& image,bool sharedService,bool allowSharedClock) const {
    std::lock_guard lock(m_callbackState->mutex);
    const bool service=sharedService || static_cast<bool>(image.serviceBinding);
    if(m_controller.isRunning() || m_controller.arenaBridge().isOpen() ||
       (m_checkedRuntime && (!(service?m_checkedRuntime->reusableService():m_checkedRuntime->independentSessionRetired()) || m_checkedRuntime->running())))
        throw std::runtime_error("MCU already has an execution backend");
    LqChipCpuConfig config{};
    if(image.library.empty() || image.model.empty() || !lq_chip_cpu_config(image.descriptor.data(),image.descriptor.size(),&config) || image.model!=config.model || image.memory.empty())
        throw std::invalid_argument("invalid checked firmware profile/memory");
    const bool xtensa=image.model=="esp32-lx6" || image.model=="esp32s3-lx7";
    if(xtensa && (!image.entryPoint || !lq_chip_cpu_xtensa_config(image.descriptor.data(),image.descriptor.size(),&config)))
        throw std::invalid_argument("checked Xtensa requires a validated direct ELF entry/profile");
    if(!xtensa && image.entryPoint)throw std::invalid_argument("explicit checked PC is restricted to the Xtensa direct ELF profile");
    if(const auto* profile=dynamic_cast<const lqemu::CheckedFirmwareProfile*>(m_adapter.get())){
        if(!profile->acceptsCheckedDescriptor(image.descriptor))throw std::invalid_argument("checked firmware descriptor does not match its adapter");
        if(service && profile->independentCheckedSessions())throw std::invalid_argument("checked adapter requires independent CPU sessions");
    }
    std::vector<std::pair<uint64_t,uint64_t>> ranges;bool entryMapped=false;
    for(const auto& map:image.memory){
        const uint64_t size=map.bytes?map.bytes->size():map.size;
        if(map.managed){
            const auto r=map.managed->info(map.managedRegion);
            if(map.bytes || map.owner || map.host || map.base!=r.base || map.size!=r.size || (map.access&~r.access))
                throw std::invalid_argument("invalid owned checked firmware mapping");
        }else if(map.managedRegion)throw std::invalid_argument("owned region index without storage");
        if(!size || size>UINT32_MAX || static_cast<uint64_t>(map.base)+size>0x100000000ULL || !map.access || (map.access&~7u) ||
           (!map.managed && (map.bytes?(map.owner || map.host || map.size):(!map.owner || !map.host))))throw std::invalid_argument("invalid checked firmware memory mapping");
        for(const auto& range:ranges)if(map.base<range.second && range.first<static_cast<uint64_t>(map.base)+size)throw std::invalid_argument("overlapping checked firmware memory");
        ranges.emplace_back(map.base,static_cast<uint64_t>(map.base)+size);
        if(image.entryPoint && (map.access&4u) && *image.entryPoint>=map.base &&
           uint64_t(*image.entryPoint)<uint64_t(map.base)+size)entryMapped=true;
    }
    if(xtensa && !entryMapped)throw std::invalid_argument("checked Xtensa entry is outside executable mapped memory");
    const bool requiresClock=checkedClockSource(m_adapter.get())!=nullptr;
    const bool sharedClock=image.serviceBinding?image.serviceBinding->epoch->supportsClock():allowSharedClock;
    if(service && requiresClock && !sharedClock)throw std::runtime_error("checked shared service does not support this adapter's clock changes");
    if(image.serviceBinding && !image.serviceBinding->accepts(image.library,image.model,image.descriptor))throw std::invalid_argument("checked service profile does not match firmware");
    return requiresClock;
}
void McuComponent::loadCheckedFirmware(CheckedFirmware image) {
    if(!m_scheduler.isCurrentThreadWorker())throw std::runtime_error("checked firmware must start on Scheduler worker outside its lock");
    CheckedRuntime* runtime;
    {
        std::lock_guard lock(m_callbackState->mutex);
        validateCheckedFirmware(image);
        // Validate/copy metadata before mutating the existing module state.
        auto created=std::make_unique<CheckedRuntime>(*this,std::move(image));
        if(m_checkedRuntime){const int status=m_checkedRuntime->stop();if(status)throw std::runtime_error("checked service binding retirement failed: "+std::to_string(status));m_checkedRuntime.reset();}
        stopPolling();for(const auto& module:m_modules)module->reset();
        m_feedAllPins=true;m_pinStatesEpoch.reset();m_wakeupsEpoch.reset();
        m_checkedPosition.store({},std::memory_order_release);
        m_checkedVirtualTimeNs.store(0,std::memory_order_release);
        m_latestVirtualTimePs.store(0,std::memory_order_relaxed);m_latestVnextBVirtualTimeNs.store(0,std::memory_order_relaxed);
        m_qemuTimeOriginNs.store(m_scheduler.nowNs(),std::memory_order_relaxed);
        runtime=created.get();m_checkedRuntime=std::move(created);
        m_hasAcceptedCheckedInputs.store(runtime->usesAcceptedInputs(),std::memory_order_release);
    }
    int status;
    try{status=runtime->start();}catch(...){m_scheduler.markDirty(m_componentIndex);throw;}
    m_scheduler.markDirty(m_componentIndex);
    if(status)throw std::runtime_error("checked MCU startup failed: "+std::to_string(status));
}
int McuComponent::setCheckedIrq(unsigned line,bool level) {
    if(!m_scheduler.isCurrentThreadWorker())return -EPERM;
    std::lock_guard lock(m_callbackState->mutex);return m_checkedRuntime?m_checkedRuntime->irq(line,level):-ENODEV;
}
void McuComponent::acceptCheckedInputs(uint64_t at){
    if(!m_hasAcceptedCheckedInputs.load(std::memory_order_acquire))return;
    std::lock_guard lock(m_callbackState->mutex);
    if(m_checkedRuntime)m_checkedRuntime->acceptInputs(at);
}
bool McuComponent::publishCheckedInputWindow(uint64_t at){
    std::lock_guard lock(m_callbackState->mutex);
    return m_checkedRuntime && m_checkedRuntime->publishAcceptedInputWindow(at);
}
}
