// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedCpuService.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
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
struct CheckedCpuService::State {
    std::filesystem::path library;std::vector<Core> cores;std::string engineName;
    const LqCpuServiceApi *api=nullptr;LqCpuService *service=nullptr;void *module=nullptr;
    const LqCpuServiceTimeApi *timeApi=nullptr;
    const LqCpuServiceSyncApi *syncApi=nullptr;
    const LqCpuClockApi *clockApi=nullptr;
    const LqCpuIdleApi *idleApi=nullptr;
    const LqCpuIoAdmissionApi *ioApi=nullptr;
    std::thread::id owner;bool attempted=false,ready=false,terminal=false;
};
CheckedCpuService::CheckedCpuService(const std::filesystem::path& library,std::vector<Core> cores):m_state(std::make_shared<State>())
{
    if(cores.empty() || cores.size()>std::numeric_limits<uint32_t>::max())throw std::invalid_argument("checked service needs core profiles");
    for(const auto& core:cores)if(core.model.empty() || core.descriptor.empty())throw std::invalid_argument("checked service has an empty profile");
    const auto xtensa=[](const Core& core){return core.model=="esp32-lx6" || core.model=="esp32s3-lx7";};
    const bool usesXtensa=xtensa(cores.front());
    if(std::any_of(cores.begin(),cores.end(),[&](const Core& core){return xtensa(core)!=usesXtensa;}))
        throw std::invalid_argument("checked service cannot mix CPU architectures");
    m_state->engineName=usesXtensa?"tcg-xtensa":"tcg-arm";
    m_state->library=std::filesystem::absolute(library);m_state->cores=std::move(cores);
}
int CheckedCpuService::start()
{
    auto& s=*m_state;
    if(s.attempted && s.owner!=std::this_thread::get_id())return -EPERM;
    if(s.terminal)return -EBUSY;
    if(s.ready)return -EALREADY;
    if(!s.attempted) {
        s.owner=std::this_thread::get_id();s.attempted=true;
    }
    if(!s.service) {
#ifdef _WIN32
        if(!s.module) {
            s.module=LoadLibraryExW(s.library.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
            if(!s.module)throw std::runtime_error("checked service library load failed: "+std::to_string(GetLastError()));
        }
        auto module=static_cast<HMODULE>(s.module);
        const LqCpuServiceTimeApi *timeApi=nullptr;
        const LqCpuServiceSyncApi *syncApi=nullptr;
        const LqCpuClockApi *clockApi=nullptr;
        const LqCpuIdleApi *idleApi=nullptr;
        using Lookup=const LqCpuServiceApi*(*)(const char*,uint32_t);
        auto lookup=reinterpret_cast<Lookup>(GetProcAddress(module,"lq_cpu_service_api"));
        auto api=lookup?lookup(s.engineName.c_str(),LQ_CPU_SERVICE_API_VERSION):nullptr;
        const uint32_t required=LQ_CPU_SERVICE_REUSABLE_SESSIONS|LQ_CPU_SERVICE_SERIAL_OWNER;
        if(!api || api->api_version!=LQ_CPU_SERVICE_API_VERSION || api->struct_size<sizeof(LqCpuServiceApi) ||
           (api->flags&required)!=required || !(api->supported_cpu_ops&LQ_CPU_SERVICE_BASIC_OPS) ||
           s.cores.size()>api->max_cores || !api->create || !api->start || !api->open || !api->close || !api->cpu)
            throw std::runtime_error("checked service capability is missing or incompatible");
        auto cpu=api->cpu;
        if(cpu->api_version!=LQ_CPU_CHECKED_API_VERSION || !cpu->name || !cpu->start || !cpu->close || !cpu->reset || !cpu->map ||
           !cpu->run || !cpu->request_exit || !cpu->cycles || !cpu->set_irq || !cpu->get_reg || !cpu->set_reg ||
           !cpu->debug_access || !cpu->breakpoint || !cpu->watchpoint || !cpu->invalidate || !cpu->save || !cpu->load || !cpu->idle)
            throw std::runtime_error("checked service CPU table is incomplete");
        using TimeLookup=const LqCpuServiceTimeApi*(*)(const char*,uint32_t);
        auto timeLookup=reinterpret_cast<TimeLookup>(GetProcAddress(module,"lq_cpu_service_time_api"));
        if(timeLookup) {
            timeApi=timeLookup(s.engineName.c_str(),LQ_CPU_SERVICE_TIME_API_VERSION);
            if(!timeApi || timeApi->api_version!=LQ_CPU_SERVICE_TIME_API_VERSION || timeApi->struct_size<sizeof(LqCpuServiceTimeApi) || !timeApi->sample)
                throw std::runtime_error("checked service time capability is incompatible");
        }
        using SyncLookup=const LqCpuServiceSyncApi*(*)(const char*,uint32_t);
        auto syncLookup=reinterpret_cast<SyncLookup>(GetProcAddress(module,"lq_cpu_service_sync_api"));
        if(syncLookup) {
            syncApi=syncLookup(s.engineName.c_str(),LQ_CPU_SERVICE_SYNC_API_VERSION);
            if(!syncApi || syncApi->api_version!=LQ_CPU_SERVICE_SYNC_API_VERSION || syncApi->struct_size<sizeof(LqCpuServiceSyncApi) || !syncApi->join || !syncApi->begin)
                throw std::runtime_error("checked service synchronization capability is incompatible");
        }
        if((api->supported_cpu_ops&LQ_CPU_SERVICE_IDLE_OPS) && !syncApi)
            throw std::runtime_error("checked service idle capability needs synchronization");
        if((api->supported_cpu_ops&LQ_CPU_SERVICE_CLOCK_OPS) && s.cores.size()==1) {
            using ClockLookup=const LqCpuClockApi*(*)(const char*,uint32_t);
            auto lookupClock=reinterpret_cast<ClockLookup>(GetProcAddress(module,"lq_cpu_clock_api"));
            auto clock=lookupClock?lookupClock(cpu->name,LQ_CPU_CLOCK_API_VERSION):nullptr;
            if(!clock || clock->api_version!=LQ_CPU_CLOCK_API_VERSION || !clock->get || !clock->set_hz)
                throw std::runtime_error("checked service clock capability is incompatible");
            clockApi=clock;
        }
        if(std::any_of(s.cores.begin(),s.cores.end(),[](const Core& core){return core.requiresClock;}) && !clockApi)
            throw std::runtime_error("checked service plan requires a supported single-core clock capability");
        if(api->supported_cpu_ops&LQ_CPU_SERVICE_IDLE_OPS) {
            using IdleLookup=const LqCpuIdleApi*(*)(const char*,uint32_t);
            auto lookupIdle=reinterpret_cast<IdleLookup>(GetProcAddress(module,"lq_cpu_idle_api"));
            auto idle=lookupIdle?lookupIdle(cpu->name,LQ_CPU_IDLE_API_VERSION):nullptr;
            if(idle && (idle->api_version!=LQ_CPU_IDLE_API_VERSION || idle->struct_size<sizeof(LqCpuIdleApi) || !idle->query))
                throw std::runtime_error("checked service idle query capability is incompatible");
            idleApi=idle;
        }
        using IoLookup=const LqCpuIoAdmissionApi*(*)(const char*,uint32_t);
        const auto ioLookup=reinterpret_cast<IoLookup>(GetProcAddress(module,"lq_cpu_io_admission_api"));
        const auto* io=ioLookup?ioLookup(cpu->name,LQ_CPU_IO_ADMISSION_API_VERSION):nullptr;
        if(io && (io->api_version!=LQ_CPU_IO_ADMISSION_API_VERSION || io->struct_size<sizeof(LqCpuIoAdmissionApi) ||
            (io->flags&~LQ_CPU_IO_ADMISSION_EXPERIMENTAL) || io->reserved || !io->get || !io->configure))
            throw std::runtime_error("checked IO admission capability is incompatible");
        s.api=api;s.timeApi=timeApi;s.syncApi=syncApi;s.clockApi=clockApi;s.idleApi=idleApi;s.ioApi=io;
        std::vector<LqCpuCreateInfo> profiles;profiles.reserve(s.cores.size());
        for(const auto& core:s.cores)profiles.push_back({LQ_CPU_CHECKED_API_VERSION,core.model.c_str(),core.descriptor.data(),core.descriptor.size()});
        LqCpuServiceInfo info{LQ_CPU_SERVICE_API_VERSION,static_cast<uint32_t>(profiles.size()),profiles.data()};
        const int status=api->create(&info,&s.service);if(status)return status;
#else
        throw std::runtime_error("checked native service is currently Windows-only");
#endif
    }
    if(!s.service)return -EBUSY;
    const int status=s.api->start(s.service);if(!status)s.ready=true;return status;
}
int CheckedCpuService::openCore(uint32_t index,const LqCpuHost* host,LqCpu** out,const LqCpuEngineChecked** table)
{
    auto& s=*m_state;
    if(!out || !table || index>=s.cores.size())return -EINVAL;
    if(s.attempted && s.owner!=std::this_thread::get_id())return -EPERM;
    if(!s.ready || !s.service || s.terminal)return -EBUSY;
    LqCpu *created=nullptr;const int status=s.api->open(s.service,index,host,&created);
    if(!status){*out=created;*table=s.api->cpu;}return status;
}
int CheckedCpuService::close()
{
    auto& s=*m_state;
    if(s.attempted && s.owner!=std::this_thread::get_id())return -EPERM;
    if(!s.service)return 0;
    const int status=s.api->close(&s.service);
    if(!status){s.ready=false;s.terminal=true;}return status;
}
bool CheckedCpuService::closed() const{return !m_state->service;}
uint32_t CheckedCpuService::flags() const{return m_state->api?m_state->api->flags:0;}
uint64_t CheckedCpuService::supportedOperations() const{return m_state->api?m_state->api->supported_cpu_ops:0;}
uint32_t CheckedCpuService::coreCount() const{return static_cast<uint32_t>(m_state->cores.size());}
bool CheckedCpuService::supportsClock() const{return m_state->clockApi!=nullptr;}
const LqCpuClockApi* CheckedCpuService::clockApi() const{return m_state->clockApi;}
const LqCpuIdleApi* CheckedCpuService::idleApi() const{return m_state->idleApi;}
const LqCpuIoAdmissionApi* CheckedCpuService::ioAdmissionApi() const{return m_state->ioApi;}
bool CheckedCpuService::acceptsCore(uint32_t index,const std::filesystem::path& library,const std::string& model,std::span<const uint8_t> descriptor) const
{
    if(index>=m_state->cores.size() || std::filesystem::absolute(library).lexically_normal()!=m_state->library.lexically_normal())return false;
    const auto& core=m_state->cores[index];return model==core.model && descriptor.size()==core.descriptor.size() && std::equal(descriptor.begin(),descriptor.end(),core.descriptor.begin());
}
int CheckedCpuService::sampleTime(uint32_t core,LqCpuServiceTimeSample& out) const
{
    auto& s=*m_state;
    if(s.attempted && s.owner!=std::this_thread::get_id())return -EPERM;
    if(core>=s.cores.size())return -EINVAL;
    if(!s.ready || !s.service || s.terminal)return -EBUSY;
    return s.timeApi?s.timeApi->sample(s.service,core,&out):-ENOTSUP;
}
int CheckedCpuService::joinTime(uint32_t core,LqCpuServiceTimeSample& out)
{
    auto& s=*m_state;
    if(s.attempted && s.owner!=std::this_thread::get_id())return -EPERM;
    if(core>=s.cores.size())return -EINVAL;
    if(!s.ready || !s.service || s.terminal)return -EBUSY;
    return s.syncApi?s.syncApi->join(s.service,core,&out):-ENOTSUP;
}
int CheckedCpuService::beginTime(LqCpuServiceTimeSample& out)
{
    auto& s=*m_state;
    if(s.attempted && s.owner!=std::this_thread::get_id())return -EPERM;
    if(!s.ready || !s.service || s.terminal)return -EBUSY;
    return s.syncApi?s.syncApi->begin(s.service,&out):-ENOTSUP;
}
CheckedCpuService::~CheckedCpuService()
{
    if(closed())return;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);int status=0;
    do {
        status=close();if(!status)return;
        if(status!=-EAGAIN && status!=-EBUSY)break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }while(std::chrono::steady_clock::now()<deadline);
    std::fprintf(stderr,"checked service cleanup quarantined: status=%d\n",status);
    static auto* mutex=new std::mutex;static auto* retained=new std::vector<std::shared_ptr<State>>;
    std::lock_guard lock(*mutex);retained->push_back(std::move(m_state));
}
}
