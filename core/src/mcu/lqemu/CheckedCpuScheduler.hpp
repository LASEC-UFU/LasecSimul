// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "CheckedCpuSession.hpp"
#include "CheckedCpuService.hpp"
#include "simulation/Scheduler.hpp"
#include "lqemu/time.h"
#include <atomic>
#include <vector>

namespace lasecsimul::mcu::lqemu {
struct CheckedServiceBinding;
/** Experimental board driver. All external input scheduling
 * and board mutation must be serialized on the Scheduler worker; external
 * threads marshal commands there. Quiet events cannot reach CPU inputs.
 * The board/driver outlive the worker and all queued MMIO commits. Native
 * timers still belong to the provider. Reset while active and
 * a foreign preloaded native module are unsupported. Wall pacing stays in
 * Scheduler and never changes the physical clock or virtual timestamps. */
class CheckedCpuScheduler final {
public:
    enum class Inputs { Discrete,Continuous };
    struct Read {
        uint32_t value;
        std::function<void()> commit; // optional side effect, at the access time
    };
    struct Board {
        // Lookahead/discrete reads sample without visible side effects. A
        // continuous legacy read may consume state at the current accepted
        // instant; its commit publishes pin/wakeup changes before resuming CPU.
        std::function<Read(uint32_t,unsigned,uint64_t)> read;
        std::function<void(uint32_t,uint32_t,unsigned,uint64_t)> write;
        // Accepted input publication, outside native callbacks and Core lock.
        std::function<void(uint64_t)> beforeRun;
        // Optional clock transaction at an accounted completion boundary.
        // Deferred after MMIO commits, outside native callbacks/Core locks.
        std::function<void(uint64_t)> afterAdvance;
        std::function<bool()> boundaryPending;
        std::function<void(uint32_t,uint64_t)> acceptedInterrupt{};
        // Optional backend-owned inputs that are not published by the
        // SimulationSession-wide preparation callback.
        std::function<void(uint64_t)> prepareWindow{};
        uint32_t componentIndex=UINT32_MAX;
    };
    struct Result {
        int status=0;
        bool cancelled=false;
        bool hasStop=false;
        LqStop stop=LQ_STOP_BUDGET;
        int nativeService=0;
        uint64_t cycles=0,instructions=0;
        uint64_t windowedBatches=0,windowedCycles=0;
        uint64_t windowAttempts=0,windowRefusals=0;
        uint32_t windowRequiredKinds=0,windowMissingKinds=0;
        bool ioAdmissionAvailable=false;
        uint64_t rejoins=0; // completed global time adopted after native sleep
        uint64_t nativeRetries=0; // zero-unit, no-I/O EXITs retained in the same logical turn
        uint64_t profiledRunCalls=0,profiledRunNanoseconds=0,profiledAdmissionNanoseconds=0;
        std::exception_ptr exception;
    };
    struct ProfileSnapshot {
        uint64_t runCalls=0,runNanoseconds=0,admissionNanoseconds=0;
        uint64_t zeroUnitRuns=0,nativeRetries=0,guestCycles=0,guestInstructions=0;
        uint64_t futureReadReceipts=0,committedFutureReadReceipts=0;
        uint64_t windowedBatches=0,windowedCycles=0,windowAttempts=0,windowRefusals=0;
        uint64_t windowEventCaps=0,windowRunUntilCaps=0,windowStepCaps=0,windowPacingCaps=0;
        uint64_t windowExactCaps=0,windowConsumerCaps=0,windowProducerCaps=0;
        uint64_t windowQuietEventCaps=0;
        uint64_t windowEventTimers=0,windowEventCallbacks=0,windowAttributedCallbacks=0;
        uint64_t windowScheduleAtCallbacks=0,windowScheduleAtInWindowCallbacks=0,windowScheduleEventCallbacks=0;
        uint64_t windowUnlockedCallbacks=0,windowComponentCallbacks=0;
        uint64_t windowHardEvents=0,windowSoftEvents=0,windowAfterSettledEvents=0;
        uint64_t scheduledCommits=0;
        uint64_t mmioReadCommits=0,mmioWriteCommits=0,afterAdvanceCommits=0,stagedWriteCommits=0;
        uint64_t stagedWritesAtNextTimer=0,stagedWritesWithTimerAtTimestamp=0;
        uint64_t stagedWritesTimerBefore=0,stagedWritesTimerAfter=0;
        uint64_t stagedWritesTimerWithin100Ns=0,stagedWritesTimerWithin1000Ns=0;
        uint64_t stagedWriteTimestampGroups=0,stagedWritesSharingTimestamp=0;
        uint32_t stagedWriteSourceComponent=UINT32_MAX;
        uint32_t lastWindowEventComponent=UINT32_MAX;
        uint32_t lastWindowCallbackComponent=UINT32_MAX;
    };
    using Stopped=std::function<void(const Result&)>;
    class ServiceEpoch {
    public:
        bool supportsClock() const {return service && service->supportsClock();}
    private:
        friend class CheckedCpuScheduler;
        friend struct CheckedServiceBinding;
        simulation::Scheduler *scheduler=nullptr;
        std::shared_ptr<CheckedCpuService> service;
        uint64_t originNs=0;
        LqTime offsetPs=0;
        std::vector<LqCpuServiceTimeSample> initial;
        mutable std::vector<CheckedCpuScheduler*> participants; // owner or after worker join
    };
    // On the worker, after service start and before opening any CPU binding.
    // All drivers in this cohort start at this same accepted Core instant.
    // A new epoch requires every prior binding closed. Native origin and
    // fractional phase are retained, including reuse of a stopped cohort.
    static std::shared_ptr<const ServiceEpoch> serviceEpoch(simulation::Scheduler&,std::shared_ptr<CheckedCpuService>);
    CheckedCpuScheduler(simulation::Scheduler&,const std::filesystem::path& library,
                        const std::string& model,std::span<const uint8_t> descriptor,
                        Board,Stopped,uint64_t maximumCycles=4096,Inputs inputs=Inputs::Discrete,
                        bool idlePlanning=false);
    // Settled one-instruction grants: other MCU outputs can become inputs at
    // every completion edge. Native idle/clock capabilities are still needed
    // for WFI/clock changes; absence fails explicitly, never invents time.
    CheckedCpuScheduler(simulation::Scheduler&,std::shared_ptr<const ServiceEpoch>,uint32_t core,
                        Board,Stopped,bool idlePlanning=false);
    ~CheckedCpuScheduler();
    CheckedCpuScheduler(const CheckedCpuScheduler&)=delete;
    CheckedCpuScheduler& operator=(const CheckedCpuScheduler&)=delete;
    // prepare maps/resets but must execute no guest instructions.
    int start(const std::function<int(CheckedCpuSession&)>& prepare);
    // Publish the native CPU state as stable for an accepted interval. The
    // Scheduler still intersects this promise with every other producer and
    // queued event before any caller may use the interval for batching.
    bool publishAcceptedInputWindow(uint64_t acceptedNs,uint64_t stableUntilNs);
    bool requestStop(); // thread-safe; retirement remains on the worker
    bool defersIdleIrq() const { return m_idlePlanning && m_sleeping; } // owner-only; planned idle is active
    bool defersInputIrq() const { return m_sleeping && (m_idlePlanning || m_epoch); } // owner-only; native call must wait for admission
    void wakeForInput(); // queues an owner boundary; safe while Core/component locks are held
    uint64_t positionNs() const { return m_position->load(std::memory_order_acquire); }
    std::shared_ptr<const std::atomic<uint64_t>> positionSource() const { return m_position; }
    int close(); // only once stopped, on the worker; retryable
    // Owner-thread teardown, including while paused/holding the Core command
    // lock. Cancels queued commits; does not execute Scheduler callbacks.
    int abort();
    // Owner outside Core/component locks, at an accounted completion edge.
    // Rebase both clock representations without changing elapsed counters.
    int setFrequency(uint64_t hz);
    CheckedCpuSession& session() { return m_cpu; } // owner-only debug/IRQ; no active reset/run
    const Result& result() const { return m_result; } // owner or after joining worker
    ProfileSnapshot profileSnapshot() const {
        return {m_profiledRunCalls.load(std::memory_order_relaxed),
                m_profiledRunNanoseconds.load(std::memory_order_relaxed),
                m_profiledAdmissionNanoseconds.load(std::memory_order_relaxed),
                m_profiledZeroUnitRuns.load(std::memory_order_relaxed),
                m_profiledNativeRetries.load(std::memory_order_relaxed),
                m_profiledGuestCycles.load(std::memory_order_relaxed),
                m_profiledGuestInstructions.load(std::memory_order_relaxed),
                m_futureReadReceipts.load(std::memory_order_relaxed),
                m_committedFutureReadReceipts.load(std::memory_order_relaxed),
                m_profiledWindowedBatches.load(std::memory_order_relaxed),
                m_profiledWindowedCycles.load(std::memory_order_relaxed),
                m_profiledWindowAttempts.load(std::memory_order_relaxed),
                m_profiledWindowRefusals.load(std::memory_order_relaxed),
                m_profiledWindowEventCaps.load(std::memory_order_relaxed),
                m_profiledWindowRunUntilCaps.load(std::memory_order_relaxed),
                m_profiledWindowStepCaps.load(std::memory_order_relaxed),
                m_profiledWindowPacingCaps.load(std::memory_order_relaxed),
                m_profiledWindowExactCaps.load(std::memory_order_relaxed),
                m_profiledWindowConsumerCaps.load(std::memory_order_relaxed),
                m_profiledWindowProducerCaps.load(std::memory_order_relaxed),
                m_profiledWindowQuietEventCaps.load(std::memory_order_relaxed),
                m_profiledWindowEventTimers.load(std::memory_order_relaxed),
                m_profiledWindowEventCallbacks.load(std::memory_order_relaxed),
                m_profiledWindowAttributedCallbacks.load(std::memory_order_relaxed),
                m_profiledWindowScheduleAtCallbacks.load(std::memory_order_relaxed),
                m_profiledWindowScheduleAtInWindowCallbacks.load(std::memory_order_relaxed),
                m_profiledWindowScheduleEventCallbacks.load(std::memory_order_relaxed),
                m_profiledWindowUnlockedCallbacks.load(std::memory_order_relaxed),
                m_profiledWindowComponentCallbacks.load(std::memory_order_relaxed),
                m_profiledWindowHardEvents.load(std::memory_order_relaxed),
                m_profiledWindowSoftEvents.load(std::memory_order_relaxed),
                m_profiledWindowAfterSettledEvents.load(std::memory_order_relaxed),
                m_profiledScheduledCommits.load(std::memory_order_relaxed),
                m_profiledMmioReadCommits.load(std::memory_order_relaxed),
                m_profiledMmioWriteCommits.load(std::memory_order_relaxed),
                m_profiledAfterAdvanceCommits.load(std::memory_order_relaxed),
                m_profiledStagedWriteCommits.load(std::memory_order_relaxed),
                m_profiledStagedWritesAtNextTimer.load(std::memory_order_relaxed),
                m_profiledStagedWritesWithTimerAtTimestamp.load(std::memory_order_relaxed),
                m_profiledStagedWritesTimerBefore.load(std::memory_order_relaxed),
                m_profiledStagedWritesTimerAfter.load(std::memory_order_relaxed),
                m_profiledStagedWritesTimerWithin100Ns.load(std::memory_order_relaxed),
                m_profiledStagedWritesTimerWithin1000Ns.load(std::memory_order_relaxed),
                m_profiledStagedWriteTimestampGroups.load(std::memory_order_relaxed),
                m_profiledStagedWritesSharingTimestamp.load(std::memory_order_relaxed),
                m_profiledStagedWriteSourceComponent.load(std::memory_order_relaxed),
                m_profiledLastWindowEventComponent.load(std::memory_order_relaxed),
                m_profiledLastWindowCallbackComponent.load(std::memory_order_relaxed)};
    }
private:
    enum class CommitKind : uint8_t { MmioRead, MmioWrite, AfterAdvance, StagedWrite };
    struct StagedWrite { uint64_t cycle,ns; std::function<void()> action; };
    simulation::Scheduler& m_scheduler;
    Board m_board;
    Stopped m_stopped;
    std::shared_ptr<const ServiceEpoch> m_epoch;
    uint32_t m_core=0;
    uint64_t m_generation=0;
    std::shared_ptr<std::atomic<bool>> m_live=std::make_shared<std::atomic<bool>>(true);
    CheckedCpuSession m_cpu;
    std::shared_ptr<simulation::InputDomain::Producer> m_inputProducer;
    std::shared_ptr<simulation::Scheduler::Timer> m_timer;
    LqClock m_clock{};
    LqTime m_originPs=0;
    uint64_t m_hz=0,m_maximum=0,m_version=0;
    uint64_t m_armedNs=0; // owner-only; preserves cohort FIFO at a shared idle boundary
    uint64_t m_inputReadyNs=UINT64_MAX; // first guest unit after a cohort input publication
    bool m_started=false,m_active=false,m_sleeping=false,m_terminal=false;
    bool m_mmioThisRun=false;
    bool m_wakeJoin=false;
    bool m_idlePlanning=false;
    bool m_idleWaiting=false;
    bool m_skipEmptyPump=false; // continuous ARM, exclusive or a one-core service
    // Opt-in for the existing discrete-input contract only. Continuous boards
    // still need a producer/solver reservation before they can run ahead.
    bool m_discreteAdmission=false;
    bool m_windowedBatch=false; // live only while a globally reserved CPU quantum is executing
    bool m_atomicAdmission=false,m_admissionRevisionValid=false;
    uint64_t m_admissionGeneration=0,m_admissionRevision=0;
    std::vector<StagedWrite> m_stagedWrites; // future MMIO commits wait for instruction retirement
    bool m_stepPlanning=false,m_planPending=false;
    LqCpuStepPlan m_plan{};
    std::atomic<bool> m_wakeTaskPending{false};
    std::atomic<bool> m_inputWakePending{false};
    const bool m_continuous;
    unsigned m_stalls=0;
    bool planIdle(uint64_t now,uint64_t horizon);
    void sleeping(bool value);
    void wakePeers();
    bool cohortCanSkip() const;
    int runNative(uint64_t budget,LqCpuCheckedRun& run);
    std::atomic<bool> m_cancel{false};
    std::shared_ptr<std::atomic<uint64_t>> m_position=std::make_shared<std::atomic<uint64_t>>(0);
    Result m_result;
    std::atomic<uint64_t> m_profiledRunCalls{0},m_profiledRunNanoseconds{0},m_profiledAdmissionNanoseconds{0};
    std::atomic<uint64_t> m_profiledZeroUnitRuns{0},m_profiledNativeRetries{0},m_profiledGuestCycles{0},m_profiledGuestInstructions{0};
    std::atomic<uint64_t> m_futureReadReceipts{0},m_committedFutureReadReceipts{0};
    std::atomic<uint64_t> m_profiledWindowedBatches{0},m_profiledWindowedCycles{0},m_profiledWindowAttempts{0},m_profiledWindowRefusals{0};
    std::atomic<uint64_t> m_profiledWindowEventCaps{0},m_profiledWindowRunUntilCaps{0},m_profiledWindowStepCaps{0},m_profiledWindowPacingCaps{0};
    std::atomic<uint64_t> m_profiledWindowExactCaps{0},m_profiledWindowConsumerCaps{0},m_profiledWindowProducerCaps{0};
    std::atomic<uint64_t> m_profiledWindowQuietEventCaps{0};
    std::atomic<uint64_t> m_profiledMmioReadCommits{0},m_profiledMmioWriteCommits{0};
    std::atomic<uint64_t> m_profiledAfterAdvanceCommits{0},m_profiledStagedWriteCommits{0};
    std::atomic<uint64_t> m_profiledStagedWritesAtNextTimer{0};
    std::atomic<uint64_t> m_profiledStagedWritesWithTimerAtTimestamp{0};
    std::atomic<uint64_t> m_profiledStagedWritesTimerBefore{0},m_profiledStagedWritesTimerAfter{0};
    std::atomic<uint64_t> m_profiledStagedWritesTimerWithin100Ns{0},m_profiledStagedWritesTimerWithin1000Ns{0};
    std::atomic<uint64_t> m_profiledStagedWriteTimestampGroups{0},m_profiledStagedWritesSharingTimestamp{0};
    bool m_profiledHasStagedWriteTimestamp=false;
    uint64_t m_profiledLastStagedWriteTimestamp=0;
    std::atomic<uint64_t> m_profiledWindowEventTimers{0},m_profiledWindowEventCallbacks{0};
    std::atomic<uint64_t> m_profiledWindowScheduleAtCallbacks{0},m_profiledWindowScheduleAtInWindowCallbacks{0};
    std::atomic<uint64_t> m_profiledWindowScheduleEventCallbacks{0},m_profiledWindowUnlockedCallbacks{0};
    std::atomic<uint64_t> m_profiledWindowComponentCallbacks{0};
    std::atomic<uint64_t> m_profiledWindowAttributedCallbacks{0};
    std::atomic<uint64_t> m_profiledWindowHardEvents{0},m_profiledWindowSoftEvents{0},m_profiledWindowAfterSettledEvents{0};
    std::atomic<uint64_t> m_profiledScheduledCommits{0};
    std::atomic<uint32_t> m_profiledLastWindowEventComponent{UINT32_MAX};
    std::atomic<uint32_t> m_profiledLastWindowCallbackComponent{UINT32_MAX};
    std::atomic<uint32_t> m_profiledStagedWriteSourceComponent{UINT32_MAX};
    uint64_t edgeNs(uint64_t cycles) const;
    void arm(uint64_t ns);
    void pump() noexcept;
    void step();
    void stepPlanned();
    int runAdmitted(uint64_t budget,LqCpuCheckedRun&,LqCpuIoAdmissionState&);
    void settleStagedWrites(const LqCpuIoAdmissionState&,bool failed,
        const simulation::InputDomain::Lease* lease=nullptr);
    void account(uint64_t cycles,uint64_t instructions,uint64_t budget,bool wakeJoin=false);
    void complete();
    void fail(int status,std::exception_ptr error={});
    void commit(uint64_t ns,std::function<void()> action,CommitKind kind,
        const simulation::InputDomain::Lease* lease=nullptr);
    CheckedCpuSession::Callbacks callbacks();
    void initializeTimer();
    LqClock serviceClock(const LqCpuClockState&) const;
    void joinServiceWake();
};
struct CheckedServiceBinding {
    std::shared_ptr<const CheckedCpuScheduler::ServiceEpoch> epoch;
    uint32_t core;
    bool accepts(const std::filesystem::path& library,const std::string& model,std::span<const uint8_t> descriptor) const {
        return epoch && epoch->service && epoch->service->acceptsCore(core,library,model,descriptor);
    }
};
}
