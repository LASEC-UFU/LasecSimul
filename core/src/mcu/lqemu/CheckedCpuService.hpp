#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>
#include "lqemu/cpu_service.h"
#include "lqemu/cpu_service_time.h"
#include "lqemu/cpu_clock.h"
#include "lqemu/cpu_idle.h"
#include "lqemu/cpu_io_admission.h"
namespace lasecsimul::mcu::lqemu {
class CheckedCpuSession;
/** Optional persistent native service. start/close and session operations run
 * on one simulation owner. Construction copies plans; no guest or DLL load.
 * start and close may return EAGAIN and retain all resources. CPU sessions
 * hold a shared reference; service close refuses live sessions. Modules stay
 * loaded; unsupported partial cleanup is quarantined, never force-freed. */
class CheckedCpuService final {
public:
    struct Core {std::string model;std::vector<uint8_t> descriptor;bool requiresClock=false;};
    CheckedCpuService(const std::filesystem::path&,std::vector<Core>);
    ~CheckedCpuService();
    CheckedCpuService(const CheckedCpuService&)=delete;
    CheckedCpuService& operator=(const CheckedCpuService&)=delete;
    // A pre-create refusal can be retried by the same owner. Loaded native
    // modules stay pinned; a created handle is retained across start errors.
    int start();
    int close();
    bool closed() const;
    uint32_t flags() const;
    uint64_t supportedOperations() const;
    uint32_t coreCount() const;
    bool supportsClock() const;
    bool acceptsCore(uint32_t,const std::filesystem::path&,const std::string&,std::span<const uint8_t>) const;
    int sampleTime(uint32_t core,LqCpuServiceTimeSample&) const;
    int joinTime(uint32_t core,LqCpuServiceTimeSample&);
    int beginTime(LqCpuServiceTimeSample&);
private:
    friend class CheckedCpuSession;
    struct State;std::shared_ptr<State> m_state;
    int openCore(uint32_t,const LqCpuHost*,LqCpu**,const LqCpuEngineChecked**);
    const LqCpuClockApi* clockApi() const;
    const LqCpuIdleApi* idleApi() const;
    const LqCpuIoAdmissionApi* ioAdmissionApi() const;
};
}
