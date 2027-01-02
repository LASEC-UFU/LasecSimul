// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedCpuSession.hpp"
#include "CheckedCpuService.hpp"
#include <chrono>
#include <cerrno>
#include <cstdio>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace lasecsimul::mcu::lqemu {
struct CheckedCpuSession::State {
    const LqCpuEngineChecked* api=nullptr;
    const LqCpuClockApi* clockApi=nullptr;
    const LqCpuIdleApi* idleApi=nullptr;
    const LqCpuIoAdmissionApi* ioApi=nullptr;
    const LqCpuCheckpointApi* checkpointApi=nullptr;
    const LqCpuStepApi* stepApi=nullptr;
    const LqCpuCheckpointPrefixApi* checkpointPrefixApi=nullptr;
    const LqCpuStepEventsApi* stepEvents=nullptr;
    LqCpu* cpu=nullptr;
    void* module=nullptr; // Native ARM/Xtensa stay loaded: global roots still exist
    std::filesystem::path library;
    std::string model;
    std::vector<uint8_t> descriptor;
    Callbacks callbacks;
    std::exception_ptr callbackFailure;
    std::vector<std::shared_ptr<void>> mappings;
    // Exact cycle receipt accumulated from successful run/idle completions.
    // The first query seeds it from the provider; subsequent reads avoid a
    // second owner-runtime dispatch after every one-instruction run.
    uint64_t cachedCycles=0;
    bool cachedCyclesValid=false;
    void invalidateCycles() { cachedCyclesValid=false; }
    void addCycles(uint64_t cycles) {
        if(service || !cachedCyclesValid)return;
        if(cycles>UINT64_MAX-cachedCycles){invalidateCycles();return;}
        cachedCycles+=cycles;
    }
    std::thread::id owner;
    bool attempted=false;
    bool nativeRunActive=false;
    bool unloadOnClose=false;
    mutable std::mutex requests;
    bool exitRequestsEnabled=true; // protected by requests, revoked at destruction
    std::shared_ptr<CheckedCpuService> service;
    uint32_t core=0;
    simulation::AcceptedAccessView acceptedAccess;
    std::function<bool()> invalidateInput;
};
struct NativeRunScope {
    bool& active;
    explicit NativeRunScope(bool& value):active(value){active=true;}
    ~NativeRunScope(){active=false;}
};
CheckedCpuSession::CheckedCpuSession(const std::filesystem::path& library,const std::string& model,
                                   std::span<const uint8_t> descriptor,Callbacks callbacks)
    :m_state(std::make_shared<State>())
{
    if(!callbacks.read || !callbacks.write)throw std::invalid_argument("checked CPU requires read/write callbacks");
    m_state->callbacks=std::move(callbacks);
    m_state->library=std::filesystem::absolute(library);
    m_state->model=model;
    m_state->unloadOnClose=model=="atmega328p" || model=="atmega32u4";
    m_state->descriptor.assign(descriptor.begin(),descriptor.end());
}
CheckedCpuSession::CheckedCpuSession(std::shared_ptr<CheckedCpuService> service,uint32_t core,Callbacks callbacks)
    :m_state(std::make_shared<State>())
{
    if(!service || !callbacks.read || !callbacks.write)throw std::invalid_argument("checked service session requires a service and callbacks");
    m_state->service=std::move(service);m_state->core=core;m_state->callbacks=std::move(callbacks);
}
int CheckedCpuSession::setAcceptedAccessGuard(simulation::AcceptedAccessView view,std::function<bool()> invalidate)
{
    if(m_state->attempted || m_state->invalidateInput)return -EPERM;
    if(view.retired() || !invalidate)return -EINVAL;
    m_state->acceptedAccess=std::move(view);m_state->invalidateInput=std::move(invalidate);return 0;
}
int CheckedCpuSession::start()
{
    if(m_state->attempted)return m_state->owner==std::this_thread::get_id()?-EALREADY:-EPERM;
    if(m_state->invalidateInput && (!m_state->acceptedAccess.available() || !m_state->invalidateInput()))return -EAGAIN;
    m_state->owner=std::this_thread::get_id();m_state->attempted=true;
    if(m_state->service) {
        LqCpuHost host{m_state.get(),readHost,writeHost};LqCpu *created=nullptr;const LqCpuEngineChecked *api=nullptr;
        const int status=m_state->service->openCore(m_state->core,&host,&created,&api);if(status)return status;
        m_state->clockApi=m_state->service->clockApi();
        m_state->idleApi=m_state->service->idleApi();
        m_state->ioApi=m_state->service->ioAdmissionApi();
        m_state->api=api;{std::lock_guard lock(m_state->requests);m_state->cpu=created;}
        return api->start(created);
    }
#ifdef _WIN32
    // QEMU's module constructors attach an RCU reader to the loading thread.
    // Bootstrap detaches that same thread before creating the IO/CPU owners.
    const auto module=LoadLibraryExW(m_state->library.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if(!module)throw std::runtime_error("checked CPU library load failed: "+std::to_string(GetLastError()));
    {std::lock_guard lock(m_state->requests);m_state->module=module;}
    using Lookup=const LqCpuEngineChecked*(*)(const char*,uint32_t);
    const auto lookup=reinterpret_cast<Lookup>(GetProcAddress(module,"lq_cpu_engine_checked"));
    const bool xtensa=m_state->model=="esp32-lx6" || m_state->model=="esp32s3-lx7";
    const char* engine=m_state->unloadOnClose?"avr-experimental":xtensa?"tcg-xtensa":"tcg-arm";
    const auto* api=lookup?lookup(engine,LQ_CPU_CHECKED_API_VERSION):nullptr;
    if(!api || api->api_version!=LQ_CPU_CHECKED_API_VERSION || !api->models ||
       !api->create || !api->start || !api->close || !api->reset || !api->map || !api->run || !api->request_exit ||
       !api->set_irq || !api->cycles || !api->get_reg || !api->set_reg || !api->debug_access ||
       !api->breakpoint || !api->watchpoint || !api->invalidate || !api->save || !api->load || !api->idle)
        throw std::runtime_error("checked CPU library has an incomplete or incompatible v2 table");
    m_state->api=api;
    using IdleLookup=const LqCpuIdleApi*(*)(const char*,uint32_t);
    const auto idleLookup=reinterpret_cast<IdleLookup>(GetProcAddress(module,"lq_cpu_idle_api"));
    if(idleLookup){const auto* idleApi=idleLookup(engine,LQ_CPU_IDLE_API_VERSION);
        if(!idleApi || idleApi->api_version!=LQ_CPU_IDLE_API_VERSION || idleApi->struct_size<sizeof(LqCpuIdleApi) || !idleApi->query)
            throw std::runtime_error("checked CPU library has an incompatible idle query capability");
        m_state->idleApi=idleApi;}
    using ClockLookup=const LqCpuClockApi*(*)(const char*,uint32_t);
    const auto clockLookup=reinterpret_cast<ClockLookup>(GetProcAddress(module,"lq_cpu_clock_api"));
    if(clockLookup){const auto* clockApi=clockLookup(engine,LQ_CPU_CLOCK_API_VERSION);
        if(!clockApi || clockApi->api_version!=LQ_CPU_CLOCK_API_VERSION || !clockApi->get || !clockApi->set_hz)throw std::runtime_error("checked CPU library has an incompatible clock capability");
        m_state->clockApi=clockApi;}
    using IoLookup=const LqCpuIoAdmissionApi*(*)(const char*,uint32_t);
    const auto ioLookup=reinterpret_cast<IoLookup>(GetProcAddress(module,"lq_cpu_io_admission_api"));
    if(ioLookup){const auto* io=ioLookup(engine,LQ_CPU_IO_ADMISSION_API_VERSION);
        if(io && (io->api_version!=LQ_CPU_IO_ADMISSION_API_VERSION || io->struct_size<offsetof(LqCpuIoAdmissionApi,run_admitted) ||
            (io->flags&~LQ_CPU_IO_ADMISSION_EXPERIMENTAL) || io->reserved || !io->get || !io->configure))
            throw std::runtime_error("checked IO admission capability is incompatible");
        m_state->ioApi=io;}
    using CheckpointLookup=const LqCpuCheckpointApi*(*)(const char*,uint32_t);
    const auto checkpointLookup=reinterpret_cast<CheckpointLookup>(GetProcAddress(module,"lq_cpu_checkpoint_api"));
    if(checkpointLookup){const auto* checkpoint=checkpointLookup(engine,LQ_CPU_CHECKPOINT_API_VERSION);
        if(checkpoint && (checkpoint->api_version!=LQ_CPU_CHECKPOINT_API_VERSION || checkpoint->struct_size<sizeof(LqCpuCheckpointApi) ||
            checkpoint->flags!=LQ_CPU_CHECKPOINT_EXPERIMENTAL || checkpoint->reserved ||
            !checkpoint->query || !checkpoint->begin || !checkpoint->resolve))
            throw std::runtime_error("checked CPU library has an incompatible checkpoint capability");
        m_state->checkpointApi=checkpoint;
        const auto* extended=checkpointLookup(engine,LQ_CPU_CHECKPOINT_PREFIX_API_VERSION);
        if(extended){
            const auto* prefix=reinterpret_cast<const LqCpuCheckpointPrefixApi*>(extended);
            if(extended->api_version!=LQ_CPU_CHECKPOINT_PREFIX_API_VERSION || extended->struct_size<sizeof(*prefix) ||
               extended->flags!=LQ_CPU_CHECKPOINT_EXPERIMENTAL || extended->reserved || !extended->query ||
               !extended->begin || !extended->resolve || !prefix->commit_prefix)
                throw std::runtime_error("checked CPU library has an incompatible checkpoint prefix capability");
            m_state->checkpointPrefixApi=prefix;
        }}
    using StepLookup=const LqCpuStepApi*(*)(const char*,uint32_t);
    const auto stepLookup=reinterpret_cast<StepLookup>(GetProcAddress(module,"lq_cpu_step_api"));
    if(stepLookup){uint32_t version=LQ_CPU_STEP_PHASE_API_VERSION;
        const auto* stepApi=stepLookup(engine,version);
        if(!stepApi){version=LQ_CPU_STEP_API_VERSION;stepApi=stepLookup(engine,version);}
        if(stepApi && (stepApi->api_version!=version || stepApi->struct_size<sizeof(LqCpuStepApi) ||
           !stepApi->begin || !stepApi->finish || !stepApi->cancel))throw std::runtime_error("checked CPU library has an incompatible instruction planning capability");
        m_state->stepApi=stepApi;}
    if(m_state->unloadOnClose && !m_state->stepApi)throw std::runtime_error("checked AVR host requires instruction planning");
    using EventsLookup=const LqCpuStepEventsApi*(*)(const char*,uint32_t);
    const auto eventsLookup=reinterpret_cast<EventsLookup>(GetProcAddress(module,"lq_cpu_step_events_api"));
    if(eventsLookup){const auto* events=eventsLookup(engine,LQ_CPU_STEP_EVENTS_API_VERSION);
        if(events && (events->api_version!=LQ_CPU_STEP_EVENTS_API_VERSION || events->struct_size<sizeof(LqCpuStepEventsApi) || !events->completed_irq))
            throw std::runtime_error("checked CPU library has an incompatible interrupt receipt capability");
        m_state->stepEvents=events;}
    LqCpuHost host{m_state.get(),readHost,writeHost};
    LqCpuCreateInfo info{LQ_CPU_CHECKED_API_VERSION,m_state->model.c_str(),m_state->descriptor.data(),m_state->descriptor.size()};
    LqCpu* created=nullptr;
    const int status=api->create(&info,&host,&created);
    if(status)return status;
    {std::lock_guard lock(m_state->requests);m_state->cpu=created;}
    return api->start(created);
#else
    throw std::runtime_error("checked CPU native library is currently Windows-only");
#endif
}
CheckedCpuSession::~CheckedCpuSession()
{
    {std::lock_guard lock(m_state->requests);m_state->exitRequestsEnabled=false;}
    if(closed())return;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    int status;
    do {
        status=close();if(!status)return;
        if(status!=-EAGAIN && status!=-EBUSY)break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while(std::chrono::steady_clock::now()<deadline);
    // Keep callback captures, native handle and borrowed backing together.
    // Failure is visible; wrong-thread destruction never frees live storage.
    std::fprintf(stderr,"checked CPU cleanup quarantined: status=%d\n",status);
    static auto* mutex=new std::mutex;
    static auto* retained=new std::vector<std::shared_ptr<State>>;
    std::lock_guard lock(*mutex);retained->push_back(std::move(m_state));
}
int CheckedCpuSession::ownerStatus() const
{
    if(m_state->attempted && m_state->owner!=std::this_thread::get_id())return -EPERM;
    if(!m_state->api || !m_state->cpu)return -EBUSY;
    return 0;
}
int CheckedCpuSession::accessStatus(bool external,const simulation::AcceptedAccessPermit* permit) const
{
    if(const int status=ownerStatus())return status;
    // A native run owns the complete CPU state until its callback/exit path
    // returns. This common gate covers every checked API operation (including
    // future backends) and keeps MMIO callbacks from re-entering the provider.
    if(m_state->nativeRunActive)return -EBUSY;
    if(!m_state->invalidateInput)return permit?-EAGAIN:0;
    const auto& view=m_state->acceptedAccess;
    if(permit && !external && permit->allows(view))return 0;
    if(permit || !view.available()){
        (void)m_state->invalidateInput();
        return view.retired()?-EPIPE:-EAGAIN;
    }
    if(external && !m_state->invalidateInput())return -EPIPE;
    return 0;
}
int CheckedCpuSession::close()
{
    // Check ownership before inspecting owner-thread execution state. A
    // foreign close must be refused without racing the owner's run scope.
    if(m_state->attempted && m_state->owner!=std::this_thread::get_id())return -EPERM;
    if(m_state->nativeRunActive)return -EBUSY;
    // Retirement still permits cleanup. A live private probe must restore
    // before close can release native mappings or callback captures.
    if(m_state->invalidateInput && !m_state->acceptedAccess.retired()){
        const bool valid=m_state->invalidateInput();
        if(!valid || !m_state->acceptedAccess.available())return -EAGAIN;
    }
    std::lock_guard lock(m_state->requests);
    if(m_state->cpu){
        const int status=m_state->api->close(&m_state->cpu);if(status)return status;
        m_state->mappings.clear();
    }
#ifdef _WIN32
    if(m_state->unloadOnClose && m_state->module){
        if(!FreeLibrary(static_cast<HMODULE>(m_state->module)))return -EIO;
        m_state->module=nullptr;m_state->api=nullptr;m_state->stepApi=nullptr;m_state->stepEvents=nullptr;m_state->clockApi=nullptr;m_state->idleApi=nullptr;
    }
#endif
    return 0;
}
bool CheckedCpuSession::closed() const
{std::lock_guard lock(m_state->requests);return !m_state->cpu && (!m_state->unloadOnClose || !m_state->module);}
bool CheckedCpuSession::requestExit()
{return requestExitState(m_state);}
bool CheckedCpuSession::requestExitState(const std::shared_ptr<State>& state)
{std::lock_guard lock(state->requests);return state->exitRequestsEnabled && state->cpu && state->api->request_exit(state->cpu);}
std::function<bool()> CheckedCpuSession::makeExitRequester() const
{
    const std::weak_ptr<State> weak=m_state;
    return [weak]{const auto state=weak.lock();return state && requestExitState(state);};
}
int CheckedCpuSession::map(uint32_t base,std::shared_ptr<std::vector<uint8_t>> storage,unsigned access)
{
    if(const int status=ownerStatus())return status;
    if(!storage || storage->empty() || storage->size()>std::numeric_limits<uint32_t>::max())return -EINVAL;
    return mapStorage(base,static_cast<uint32_t>(storage->size()),storage->data(),storage,access);
}
int CheckedCpuSession::mapStorage(uint32_t base,uint32_t size,void* host,std::shared_ptr<void> owner,unsigned access)
{
    if(const int status=accessStatus(true))return status;
    if(!host || !owner || !size)return -EINVAL;
    try {m_state->mappings.push_back(std::move(owner));}catch(const std::bad_alloc&){return -ENOMEM;}
    const int status=m_state->api->map(m_state->cpu,base,size,host,access);
    if(status)m_state->mappings.pop_back();
    return status;
}
int CheckedCpuSession::mapMmio(uint32_t base,uint32_t size,unsigned access)
{if(const int s=accessStatus(true))return s;return m_state->api->map(m_state->cpu,base,size,nullptr,access);}
int CheckedCpuSession::reset(LqReset kind)
{if(const int s=accessStatus(true))return s;const int status=m_state->api->reset(m_state->cpu,kind);
    m_state->invalidateCycles();return status;}
int CheckedCpuSession::run(uint64_t budget,LqCpuCheckedRun& result,const simulation::AcceptedAccessPermit* permit)
{if(const int s=accessStatus(false,permit))return s;if(m_state->nativeRunActive)return -EBUSY;
    NativeRunScope scope(m_state->nativeRunActive);const int status=m_state->api->run(m_state->cpu,budget,&result);
    if(status<0)m_state->invalidateCycles();else m_state->addCycles(result.result.cycles);return status;}
int CheckedCpuSession::idle(uint64_t maximum,LqCpuIdleResult& result,const simulation::AcceptedAccessPermit* permit)
{if(const int s=accessStatus(false,permit))return s;if(m_state->nativeRunActive)return -EBUSY;
    NativeRunScope scope(m_state->nativeRunActive);const int status=m_state->api->idle(m_state->cpu,maximum,&result);
    if(status<0)m_state->invalidateCycles();else m_state->addCycles(result.cycles);return status;}
int CheckedCpuSession::queryIdle(LqCpuIdleState& result,const simulation::AcceptedAccessPermit* permit)
{if(const int s=accessStatus(false,permit))return s;return m_state->idleApi?m_state->idleApi->query(m_state->cpu,&result):-ENOTSUP;}
int CheckedCpuSession::clock(LqCpuClockState& result,const simulation::AcceptedAccessPermit* permit)
{if(const int s=accessStatus(false,permit))return s;return m_state->clockApi?m_state->clockApi->get(m_state->cpu,&result):-ENOTSUP;}
int CheckedCpuSession::setFrequency(uint64_t hz,LqCpuClockState& result)
{if(const int s=accessStatus(true))return s;return m_state->clockApi?m_state->clockApi->set_hz(m_state->cpu,hz,&result):-ENOTSUP;}
int CheckedCpuSession::setIrq(unsigned line,bool level)
{if(const int s=accessStatus(true))return s;return m_state->api->set_irq(m_state->cpu,line,level);}
int CheckedCpuSession::cycles(uint64_t& value,const simulation::AcceptedAccessPermit* permit)
{if(const int s=accessStatus(false,permit))return s;
    // A service peer may advance shared native timers and another core's
    // clock/counter. Keep that path on its coherent provider sample.
    if(!m_state->service && m_state->cachedCyclesValid){value=m_state->cachedCycles;return 0;}
    const int status=m_state->api->cycles(m_state->cpu,&value);
    if(!status && !m_state->service){m_state->cachedCycles=value;m_state->cachedCyclesValid=true;}return status;}
int CheckedCpuSession::getReg(unsigned reg,uint64_t& value,unsigned& bits,const simulation::AcceptedAccessPermit* permit)
{if(const int s=accessStatus(false,permit))return s;return m_state->api->get_reg(m_state->cpu,reg,&value,&bits);}
int CheckedCpuSession::setReg(unsigned reg,uint64_t value)
{if(const int s=accessStatus(true))return s;return m_state->api->set_reg(m_state->cpu,reg,value);}
int CheckedCpuSession::debugAccess(uint32_t address,void* buffer,size_t length,bool write,const simulation::AcceptedAccessPermit* permit)
{if(const int s=accessStatus(write,permit))return s;return m_state->api->debug_access(m_state->cpu,address,buffer,length,write);}
int CheckedCpuSession::breakpoint(uint32_t address,bool on)
{if(const int s=accessStatus(true))return s;return m_state->api->breakpoint(m_state->cpu,address,on);}
int CheckedCpuSession::watchpoint(uint32_t address,uint32_t size,unsigned access,bool on)
{if(const int s=accessStatus(true))return s;return m_state->api->watchpoint(m_state->cpu,address,size,access,on);}
int CheckedCpuSession::invalidate(uint32_t address,size_t length)
{if(const int s=accessStatus(true))return s;return m_state->api->invalidate(m_state->cpu,address,length);}
int CheckedCpuSession::save(void* buffer,size_t length,size_t& needed,const simulation::AcceptedAccessPermit* permit)
{if(const int s=accessStatus(false,permit))return s;return m_state->api->save(m_state->cpu,buffer,length,&needed);}
int CheckedCpuSession::load(const void* buffer,size_t length)
{if(const int s=accessStatus(true))return s;const int status=m_state->api->load(m_state->cpu,buffer,length);
    m_state->invalidateCycles();return status;}
bool CheckedCpuSession::supportsIoAdmission() const
{return !ownerStatus() && m_state->ioApi;}
int CheckedCpuSession::ioAdmission(LqCpuIoAdmissionState& out,const simulation::AcceptedAccessPermit* permit)
{if(const int status=accessStatus(false,permit))return status;return m_state->ioApi?m_state->ioApi->get(m_state->cpu,&out):-ENOTSUP;}
int CheckedCpuSession::configureIoAdmission(const LqCpuIoAdmissionConfig& config,LqCpuIoAdmissionState& out,const simulation::AcceptedAccessPermit* permit)
{if(const int status=accessStatus(false,permit))return status;return m_state->ioApi?m_state->ioApi->configure(m_state->cpu,&config,&out):-ENOTSUP;}
bool CheckedCpuSession::supportsAtomicIoAdmissionRun() const
{return !ownerStatus() && m_state->ioApi && m_state->ioApi->struct_size>=offsetof(LqCpuIoAdmissionApi,run_admitted)+sizeof(m_state->ioApi->run_admitted) && m_state->ioApi->run_admitted;}
int CheckedCpuSession::runAdmitted(const LqCpuIoAdmissionConfig& config,uint64_t budget,LqCpuCheckedRun& run,
                                   LqCpuIoAdmissionState& report,const simulation::AcceptedAccessPermit* permit)
{
    if(const int status=accessStatus(false,permit))return status;
    if(!supportsAtomicIoAdmissionRun())return -ENOTSUP;
    LqCpuCheckedRun nextRun{};LqCpuIoAdmissionState nextReport{};
    NativeRunScope scope(m_state->nativeRunActive);
    const int status=m_state->ioApi->run_admitted(m_state->cpu,&config,budget,&nextRun,&nextReport);
    if(status>=0){m_state->addCycles(nextRun.result.cycles);run=nextRun;report=nextReport;}
    else m_state->invalidateCycles();
    return status;
}
bool CheckedCpuSession::supportsStepPlanning() const
{return !ownerStatus() && m_state->stepApi;}
bool CheckedCpuSession::supportsCheckpoint() const
{return !ownerStatus() && m_state->checkpointApi;}
bool CheckedCpuSession::supportsCheckpointPrefix() const
{return !ownerStatus() && m_state->checkpointPrefixApi;}
int CheckedCpuSession::beginCheckpointPrefix(const LqCpuCheckpointConfig& config,LqCpuCheckpointState& out,const simulation::AcceptedAccessPermit* permit)
{
    if(const int status=accessStatus(false,permit))return status;
    if(!m_state->checkpointPrefixApi)return -ENOTSUP;
    LqCpuCheckpointState next;const int status=m_state->checkpointPrefixApi->base.begin(m_state->cpu,&config,&next);
    m_state->invalidateCycles();
    if(!status)out=next;return status;
}
int CheckedCpuSession::commitCheckpointPrefix(const LqCpuCheckpointResolution& resolution,LqCpuCheckpointState& out,const simulation::AcceptedAccessPermit* permit)
{
    if(const int status=accessStatus(false,permit))return status;
    if(!m_state->checkpointPrefixApi)return -ENOTSUP;
    LqCpuCheckpointState next;const int status=m_state->checkpointPrefixApi->commit_prefix(m_state->cpu,&resolution,&next);
    m_state->invalidateCycles();
    if(!status)out=next;return status;
}
int CheckedCpuSession::checkpoint(LqCpuCheckpointState& out,const simulation::AcceptedAccessPermit* permit)
{
    if(const int status=accessStatus(false,permit))return status;
    if(!m_state->checkpointApi)return -ENOTSUP;
    LqCpuCheckpointState next;const int status=m_state->checkpointApi->query(m_state->cpu,&next);
    if(!status)out=next;
    return status;
}
int CheckedCpuSession::beginCheckpoint(const LqCpuCheckpointConfig& config,LqCpuCheckpointState& out,const simulation::AcceptedAccessPermit* permit)
{
    if(const int status=accessStatus(false,permit))return status;
    if(!m_state->checkpointApi)return -ENOTSUP;
    LqCpuCheckpointState next;const int status=m_state->checkpointApi->begin(m_state->cpu,&config,&next);
    m_state->invalidateCycles();
    if(!status)out=next;
    return status;
}
int CheckedCpuSession::resolveCheckpoint(const LqCpuCheckpointResolution& resolution,LqCpuCheckpointState& out,const simulation::AcceptedAccessPermit* permit)
{
    if(const int status=accessStatus(false,permit))return status;
    if(!m_state->checkpointApi)return -ENOTSUP;
    LqCpuCheckpointState next;const int status=m_state->checkpointApi->resolve(m_state->cpu,&resolution,&next);
    m_state->invalidateCycles();
    if(!status)out=next;
    return status;
}
int CheckedCpuSession::beginStep(LqCpuStepPlan& out,const simulation::AcceptedAccessPermit* permit)
{if(const int s=accessStatus(false,permit))return s;if(!m_state->stepApi)return -ENOTSUP;
    NativeRunScope scope(m_state->nativeRunActive);return m_state->stepApi->begin(m_state->cpu,&out);}
int CheckedCpuSession::finishStep(uint64_t token,LqCpuCheckedRun& out,const simulation::AcceptedAccessPermit* permit)
{if(const int s=accessStatus(false,permit))return s;if(!m_state->stepApi)return -ENOTSUP;
    NativeRunScope scope(m_state->nativeRunActive);const int status=m_state->stepApi->finish(m_state->cpu,token,&out);
    if(status<0)m_state->invalidateCycles();else m_state->addCycles(out.result.cycles);return status;}
int CheckedCpuSession::cancelStep(uint64_t token,const simulation::AcceptedAccessPermit* permit)
{if(const int s=accessStatus(false,permit))return s;if(!m_state->stepApi)return -ENOTSUP;
    NativeRunScope scope(m_state->nativeRunActive);return m_state->stepApi->cancel(m_state->cpu,token);}
bool CheckedCpuSession::supportsStepEvents() const
{return !ownerStatus() && m_state->stepEvents;}
int CheckedCpuSession::completedStepIrq(uint64_t token,uint32_t& line,const simulation::AcceptedAccessPermit* permit)
{if(const int s=accessStatus(false,permit))return s;return m_state->stepEvents?m_state->stepEvents->completed_irq(m_state->cpu,token,&line):-ENOTSUP;}
std::exception_ptr CheckedCpuSession::takeCallbackFailure(const simulation::AcceptedAccessPermit* permit)
{
    if(accessStatus(false,permit))throw std::logic_error("checked CPU callback failure must be read on its owner");
    return std::exchange(m_state->callbackFailure,{});
}
uint32_t CheckedCpuSession::readHost(void* opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult* result) noexcept
{
    auto& state=*static_cast<State*>(opaque);
    if(state.callbackFailure){result->exit=true;return 0;}
    try {return state.callbacks.read(address,size,cycle,*result);}
    catch(...){state.callbackFailure=std::current_exception();result->exit=true;return 0;}
}
void CheckedCpuSession::writeHost(void* opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult* result) noexcept
{
    auto& state=*static_cast<State*>(opaque);
    if(state.callbackFailure){result->exit=true;return;}
    try {state.callbacks.write(address,value,size,cycle,*result);}
    catch(...){state.callbackFailure=std::current_exception();result->exit=true;}
}
}
