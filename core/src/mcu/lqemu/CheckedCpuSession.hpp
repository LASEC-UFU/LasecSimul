#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>
#include "lqemu/cpu_checked.h"
#include "lqemu/cpu_clock.h"
#include "lqemu/cpu_idle.h"
#include "lqemu/cpu_io_admission.h"
#include "lqemu/cpu_checkpoint.h"
#include "lqemu/cpu_step.h"
#include "lqemu/cpu_step_events.h"
#include "simulation/AcceptedAccess.hpp"

namespace lasecsimul::mcu::lqemu {
class CheckedCpuService;

/** Core-side owner of an experimental checked CPU. Construction copies the
 * library path, model and descriptor; start loads/creates on the simulation
 * thread (and may throw on a loader/ABI error). Other methods run there,
 * except requestExit. Shared mapping storage remains alive through close;
 * callers must not resize it or change its allocation until close succeeds.
 * close is retryable; callers normally complete it on the worker before stop.
 * A failed destructor cleanup quarantines resources rather than invalidating
 * native pointers. ARM/Xtensa native modules remain loaded for process lifetime;
 * the independent AVR provider unloads after successful retirement. */
class CheckedCpuSession final {
public:
    struct Callbacks {
        std::function<uint32_t(uint32_t,unsigned,uint64_t,LqMmioResult&)> read;
        std::function<void(uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&)> write;
    };
    CheckedCpuSession(const std::filesystem::path& library,const std::string& model,
                      std::span<const uint8_t> descriptor,Callbacks callbacks);
    // Explicit optional service path; service.start must complete first.
    CheckedCpuSession(std::shared_ptr<CheckedCpuService>,uint32_t core,Callbacks);
    ~CheckedCpuSession();
    CheckedCpuSession(const CheckedCpuSession&)=delete;
    CheckedCpuSession& operator=(const CheckedCpuSession&)=delete;
    /** Install once before start. The invalidator retains metadata only and
     * revokes the declared CPU input before an external mutation/refusal.
     * The guard does not publish a future stability interval. */
    int setAcceptedAccessGuard(simulation::AcceptedAccessView,std::function<bool()> invalidate);
    int start();
    int close();
    bool requestExit();
    /** Create on the owner, then invoke from producer threads. The weak
     * requester survives this wrapper safely, returns false before start or
     * after retirement/destruction, and serializes with native close. It does
     * not retain or restart the CPU. Invoke outside Core/model locks. */
    std::function<bool()> makeExitRequester() const;
    int map(uint32_t base,std::shared_ptr<std::vector<uint8_t>> storage,unsigned access);
    int mapStorage(uint32_t base,uint32_t size,void* host,std::shared_ptr<void> owner,unsigned access);
    int mapMmio(uint32_t base,uint32_t size,unsigned access);
    int reset(LqReset kind);
    int run(uint64_t budget,LqCpuCheckedRun& result,const simulation::AcceptedAccessPermit* permit=nullptr);
    int idle(uint64_t maximum,LqCpuIdleResult& result,const simulation::AcceptedAccessPermit* permit=nullptr);
    int queryIdle(LqCpuIdleState& result,const simulation::AcceptedAccessPermit* permit=nullptr);
    bool supportsIoAdmission() const;
    int ioAdmission(LqCpuIoAdmissionState&,const simulation::AcceptedAccessPermit* permit=nullptr);
    int configureIoAdmission(const LqCpuIoAdmissionConfig&,LqCpuIoAdmissionState&,const simulation::AcceptedAccessPermit* permit=nullptr);
    bool supportsAtomicIoAdmissionRun() const;
    int runAdmitted(const LqCpuIoAdmissionConfig&,uint64_t,LqCpuCheckedRun&,LqCpuIoAdmissionState&,
                    const simulation::AcceptedAccessPermit* permit=nullptr);
    bool supportsCheckpoint() const;
    int checkpoint(LqCpuCheckpointState&,const simulation::AcceptedAccessPermit* permit=nullptr);
    int beginCheckpoint(const LqCpuCheckpointConfig&,LqCpuCheckpointState&,const simulation::AcceptedAccessPermit* permit=nullptr);
    int resolveCheckpoint(const LqCpuCheckpointResolution&,LqCpuCheckpointState&,const simulation::AcceptedAccessPermit* permit=nullptr);
    bool supportsCheckpointPrefix() const;
    int beginCheckpointPrefix(const LqCpuCheckpointConfig&,LqCpuCheckpointState&,const simulation::AcceptedAccessPermit* permit=nullptr);
    int commitCheckpointPrefix(const LqCpuCheckpointResolution&,LqCpuCheckpointState&,const simulation::AcceptedAccessPermit* permit=nullptr);
    int clock(LqCpuClockState& result,const simulation::AcceptedAccessPermit* permit=nullptr);
    int setFrequency(uint64_t hz,LqCpuClockState& result);
    int setIrq(unsigned line,bool level);
    int cycles(uint64_t& value,const simulation::AcceptedAccessPermit* permit=nullptr);
    int getReg(unsigned reg,uint64_t& value,unsigned& bits,const simulation::AcceptedAccessPermit* permit=nullptr);
    int setReg(unsigned reg,uint64_t value);
    int debugAccess(uint32_t address,void* buffer,size_t length,bool write,const simulation::AcceptedAccessPermit* permit=nullptr);
    int breakpoint(uint32_t address,bool on);
    int watchpoint(uint32_t address,uint32_t size,unsigned access,bool on);
    int invalidate(uint32_t address,size_t length);
    int save(void* buffer,size_t length,size_t& needed,const simulation::AcceptedAccessPermit* permit=nullptr);
    int load(const void* buffer,size_t length);
    bool supportsStepPlanning() const;
    int beginStep(LqCpuStepPlan&,const simulation::AcceptedAccessPermit* permit=nullptr);
    int finishStep(uint64_t token,LqCpuCheckedRun&,const simulation::AcceptedAccessPermit* permit=nullptr);
    int cancelStep(uint64_t token,const simulation::AcceptedAccessPermit* permit=nullptr);
    bool supportsStepEvents() const;
    int completedStepIrq(uint64_t token,uint32_t& line,const simulation::AcceptedAccessPermit* permit=nullptr);
    std::exception_ptr takeCallbackFailure(const simulation::AcceptedAccessPermit* permit=nullptr);
    bool closed() const;
private:
    struct State;
    std::shared_ptr<State> m_state;
    int ownerStatus() const;
    int accessStatus(bool external=false,const simulation::AcceptedAccessPermit* permit=nullptr) const;
    static bool requestExitState(const std::shared_ptr<State>&);
    static uint32_t readHost(void*,uint32_t,unsigned,uint64_t,LqMmioResult*) noexcept;
    static void writeHost(void*,uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult*) noexcept;
};
}
