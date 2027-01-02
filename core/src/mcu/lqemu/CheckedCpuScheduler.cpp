// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedCpuScheduler.hpp"
#include "lqemu/chip_cpu.h"
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace lasecsimul::mcu::lqemu {
using simulation::LockstepSync;
static constexpr uint64_t maximumNs=static_cast<uint64_t>(LQ_TIME_NEVER-1)/1000;
std::shared_ptr<const CheckedCpuScheduler::ServiceEpoch> CheckedCpuScheduler::serviceEpoch(simulation::Scheduler& scheduler,std::shared_ptr<CheckedCpuService> service)
{
    if(!service || !scheduler.isCurrentThreadWorker() || scheduler.nowNs()>maximumNs)
        throw std::invalid_argument("service epoch requires a started service on the Scheduler owner");
    auto epoch=std::make_shared<ServiceEpoch>();epoch->scheduler=&scheduler;epoch->service=std::move(service);epoch->originNs=scheduler.nowNs();
    LqCpuServiceTimeSample anchor{};const int prepared=epoch->service->beginTime(anchor);
    if(prepared && prepared!=-ENOTSUP)throw std::runtime_error("service epoch frontier refused: "+std::to_string(prepared));
    for(uint32_t i=0;i<epoch->service->coreCount();++i) {
        LqCpuServiceTimeSample sample{};int status=epoch->service->sampleTime(i,sample);
        if(status || sample.bound || sample.generation==UINT64_MAX)throw std::runtime_error("service epoch needs unbound rational cores: "+std::to_string(status));
        if(i && (sample.global.now_ps!=epoch->initial[0].global.now_ps || sample.global.phase!=epoch->initial[0].global.phase ||
                 sample.global.denominator!=epoch->initial[0].global.denominator))throw std::runtime_error("service epoch moved during sampling");
        epoch->initial.push_back(sample);
    }
    if(epoch->initial.empty())throw std::invalid_argument("service epoch has no cores");
    epoch->participants.resize(epoch->initial.size());
    epoch->offsetPs=static_cast<LqTime>(epoch->originNs*1000)-epoch->initial[0].global.now_ps;
    return epoch;
}
CheckedCpuScheduler::CheckedCpuScheduler(simulation::Scheduler& scheduler,
    const std::filesystem::path& library,const std::string& model,std::span<const uint8_t> descriptor,
    Board board,Stopped stopped,uint64_t maximumCycles,Inputs inputs,bool idlePlanning)
    :m_scheduler(scheduler),m_board(std::move(board)),m_stopped(std::move(stopped)),
     m_cpu(library,model,descriptor,callbacks()),m_maximum(maximumCycles),m_continuous(inputs==Inputs::Continuous)
{
    LqChipCpuConfig config{};
    if(!lq_chip_cpu_config(descriptor.data(),descriptor.size(),&config) || model!=config.model || !config.reset_hz)
        throw std::invalid_argument("invalid checked board descriptor");
    const char* retained=std::getenv("LASECSIMUL_LQEMU_IDLE_HORIZON");
    m_idlePlanning=idlePlanning && m_continuous && (!retained || std::string_view(retained)!="0");
    const char* emptyPump=std::getenv("LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP");
    m_skipEmptyPump=!emptyPump || std::string_view(emptyPump)=="1";
    m_hz=config.reset_hz;initializeTimer();
}
CheckedCpuScheduler::CheckedCpuScheduler(simulation::Scheduler& scheduler,std::shared_ptr<const ServiceEpoch> epoch,uint32_t core,
    Board board,Stopped stopped,bool idlePlanning)
    :m_scheduler(scheduler),m_board(std::move(board)),m_stopped(std::move(stopped)),m_epoch(std::move(epoch)),m_core(core),
     m_cpu(m_epoch?m_epoch->service:nullptr,core,callbacks()),m_maximum(1),m_continuous(true)
{
    if(!m_epoch || m_epoch->scheduler!=&scheduler || core>=m_epoch->initial.size())throw std::invalid_argument("invalid checked service epoch/core");
    const char* retained=std::getenv("LASECSIMUL_LQEMU_IDLE_HORIZON");
    m_idlePlanning=idlePlanning && (!retained || std::string_view(retained)!="0");
    const char* emptyPump=std::getenv("LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP");
    m_skipEmptyPump=m_epoch->participants.size()==1 && (!emptyPump || std::string_view(emptyPump)=="1");
    m_hz=m_epoch->initial[core].own.frequency_hz;initializeTimer();
    if(m_epoch->participants[core])throw std::invalid_argument("service epoch core already has a driver");
    m_epoch->participants[core]=this;
}
CheckedCpuSession::Callbacks CheckedCpuScheduler::callbacks()
{
    return {
        [this](uint32_t a,unsigned s,uint64_t cycle,LqMmioResult& out){
            m_mmioThisRun=true;
            if(cycle<m_result.cycles)throw std::runtime_error("MMIO cycle precedes its grant");
            const uint64_t ns=edgeNs(cycle-m_result.cycles+1);
            // Board adapters decide whether a future read is safe: only an
            // explicit pure preview can return a value ahead of its accepted
            // timestamp. The commit is queued before the CPU may resume.
            const bool futureRead=ns>m_scheduler.nowNs();
            auto read=m_board.read(a,s,ns);
            if(futureRead && !read.commit)
                throw std::logic_error("future checked MMIO read has no accepted commit receipt");
            if(read.commit){
                if(futureRead)m_futureReadReceipts.fetch_add(1,std::memory_order_relaxed);
                commit(ns,[this,action=std::move(read.commit),futureRead]{action();if(futureRead)m_committedFutureReadReceipts.fetch_add(1,std::memory_order_relaxed);},CommitKind::MmioRead);
            }
            out.exit=true;return read.value;
        },
        [this](uint32_t a,uint32_t v,unsigned s,uint64_t cycle,LqMmioResult& out){
            m_mmioThisRun=true;
            if(cycle<m_result.cycles)throw std::runtime_error("MMIO cycle precedes its grant");
            const uint64_t ns=edgeNs(cycle-m_result.cycles+1);
            auto action=[this,a,v,s,ns]{m_board.write(a,v,s,ns);};
            if((m_discreteAdmission || m_windowedBatch) && ns>m_scheduler.nowNs())m_stagedWrites.push_back({cycle,ns,std::move(action)});
            else commit(ns,std::move(action),CommitKind::MmioWrite);
            out.exit=true;
        }};
}
void CheckedCpuScheduler::initializeTimer()
{
    if(!m_board.read || !m_board.write || !m_stopped || !m_maximum || !m_hz)throw std::invalid_argument("invalid checked board callbacks/quantum");
    // Initially unknown: this declares the real CPU without promising that
    // board inputs, debug or IRQ producers are stable in future Core time.
    if(!m_inputProducer){
        m_inputProducer=std::make_shared<simulation::InputDomain::Producer>(
            m_scheduler.registerInputProducer(simulation::InputDomain::Kind::NativeCpu));
        if(m_cpu.setAcceptedAccessGuard(m_scheduler.acceptedAccessView(),[input=m_inputProducer]{return input->invalidate();}))
            throw std::logic_error("checked CPU accepted-state guard installation failed");
    }
    const std::weak_ptr<std::atomic<bool>> live=m_live;
    const auto wake=[this,live]{if(auto state=live.lock();state && state->load(std::memory_order_acquire))pump();};
    m_timer=(m_continuous || m_discreteAdmission)?simulation::Scheduler::makeSettledTimer(wake):simulation::Scheduler::makeTimer(wake);
}
LqClock CheckedCpuScheduler::serviceClock(const LqCpuClockState& sample) const
{
    LqClock result{sample.now_ps,sample.denominator,sample.phase,sample.period_num};LqTime edge=0;
    if(!lq_clock_edge(&result,0,&edge) || result.now_ps<0 ||
       (m_epoch->offsetPs>0 && result.now_ps>LQ_TIME_NEVER-1-m_epoch->offsetPs) ||
       (m_epoch->offsetPs<0 && result.now_ps< -m_epoch->offsetPs))throw std::overflow_error("service epoch clock range");
    result.now_ps+=m_epoch->offsetPs;return result;
}
CheckedCpuScheduler::~CheckedCpuScheduler()
{
    m_live->store(false,std::memory_order_release);
    if(m_epoch && m_epoch->participants[m_core]==this)m_epoch->participants[m_core]=nullptr;
    // No Scheduler lock here: teardown also runs inside its command lock.
    // Queued timers/commits retain only an invalidated weak token. Callers
    // still exclude a callback already executing before destruction.
}
void CheckedCpuScheduler::joinServiceWake()
{
    LqCpuServiceTimeSample sample{};int status=m_epoch->service->joinTime(m_core,sample);
    if(status || !sample.bound || sample.generation!=m_generation || sample.session_cycles!=m_result.cycles)
        throw std::runtime_error("checked service wake binding diverged");
    const auto own=serviceClock(sample.own),global=serviceClock(sample.global);
    if((lq_clock_compare(&m_clock,&own)<0 && lq_clock_compare(&own,&global)>0) ||
       (lq_clock_compare(&m_clock,&own)>0 && lq_clock_compare(&m_clock,&global)>0))
        throw std::runtime_error("checked service wake clock diverged");
    const auto target=lq_clock_compare(&own,&global)>0?own:global;
    LqTime acceptedEdge=0;
    if(!lq_clock_edge(&target,0,&acceptedEdge) || acceptedEdge<0 ||
       static_cast<uint64_t>(acceptedEdge)/1000+(acceptedEdge%1000!=0)>m_scheduler.nowNs())
        throw std::runtime_error("checked service wake exceeded accepted Core time");
    if(lq_clock_compare(&target,&m_clock)>0){m_clock=target;++m_result.rejoins;m_position->store(edgeNs(0),std::memory_order_release);}
}
int CheckedCpuScheduler::start(const std::function<int(CheckedCpuSession&)>& prepare)
{
    if(!m_scheduler.isCurrentThreadWorker())return -EPERM;
    if(m_started)return -EALREADY;
    const uint64_t now=m_scheduler.nowNs();
    if(m_epoch && now!=m_epoch->originNs)return -EINVAL;
    if(!prepare || now>maximumNs || !lq_clock_init(&m_clock,static_cast<LqTime>(now*1000),m_hz))return -EINVAL;
    m_originPs=m_clock.now_ps;
    m_started=true;
    int status=m_cpu.start();if(status)return status;
    if(m_board.acceptedInterrupt && (!m_cpu.supportsStepPlanning() || !m_cpu.supportsStepEvents()))return -ENOTSUP;
    status=prepare(m_cpu);if(status)return status;
    uint64_t cycles=1;status=m_cpu.cycles(cycles);if(status)return status;
    if(cycles)return -EINVAL;
    m_result.ioAdmissionAvailable=m_cpu.supportsIoAdmission();
    m_atomicAdmission=m_cpu.supportsAtomicIoAdmissionRun();
    m_stepPlanning=m_cpu.supportsStepPlanning();
    const char* admission=std::getenv("LASECSIMUL_LQEMU_DISCRETE_ADMISSION");
    if(!m_continuous && !m_stepPlanning && admission && std::string_view(admission)=="1"){
        if(!m_cpu.supportsIoAdmission())return -ENOTSUP;
        m_discreteAdmission=true;
        m_admissionRevisionValid=false;
        initializeTimer(); // no timer is armed until start completes
    }
    if(m_idlePlanning){LqCpuIdleState sample{};const int query=m_cpu.queryIdle(sample);
        if(query && query!=-ENOTSUP)return query;
        m_idlePlanning=query==0;}
    if(m_epoch) {
        LqCpuServiceTimeSample sample{};status=m_epoch->service->sampleTime(m_core,sample);if(status)return status;
        if(!sample.bound || sample.generation!=m_epoch->initial[m_core].generation+1 || sample.session_cycles)return -EPROTO;
        auto own=serviceClock(sample.own),global=serviceClock(sample.global);m_clock=lq_clock_compare(&own,&global)<0?global:own;
        m_generation=sample.generation;
    }
    m_position->store(now,std::memory_order_release);m_active=true;arm(now);return 0;
}
bool CheckedCpuScheduler::publishAcceptedInputWindow(uint64_t acceptedNs,uint64_t stableUntilNs)
{
    if(!m_scheduler.isCurrentThreadWorker() || !m_started || m_terminal || m_result.status ||
       acceptedNs!=m_scheduler.nowNs() || stableUntilNs<=acceptedNs || !m_inputProducer)
        return false;
    return m_inputProducer->publish(acceptedNs,stableUntilNs);
}
bool CheckedCpuScheduler::requestStop()
{m_cancel.store(true,std::memory_order_release);const bool requested=m_cpu.requestExit();if(requested)try{wakeForInput();}catch(...){}return requested;}
void CheckedCpuScheduler::wakeForInput()
{
    m_inputWakePending.store(true,std::memory_order_release);
    if(m_wakeTaskPending.exchange(true,std::memory_order_acq_rel))return;
    const std::weak_ptr<std::atomic<bool>> live=m_live;
    try{(void)m_scheduler.submitOwnerTask([this,live]{
        const auto state=live.lock();if(!state || !state->load(std::memory_order_acquire))return;
        m_wakeTaskPending.store(false,std::memory_order_release);if(m_active){
            // An accepted input must not move an already due settled timer
            // behind another core. Rearming equal-time timers here changes
            // cohort FIFO according to component enumeration, rather than
            // the IRQ admission order retained by ordinary stepping.
            if(m_armedNs>m_scheduler.nowNs())arm(m_scheduler.nowNs());
            wakePeers();
        }
    });}catch(...){m_wakeTaskPending.store(false,std::memory_order_release);throw;}
}
void CheckedCpuScheduler::wakePeers()
{
    if(m_idlePlanning && m_epoch)for(auto* peer:m_epoch->participants)
        if(peer && peer!=this && peer->m_active && peer->m_sleeping && peer->m_idleWaiting)peer->arm(m_scheduler.nowNs());
}
void CheckedCpuScheduler::sleeping(bool value)
{
    if(value)m_inputReadyNs=UINT64_MAX;
    const bool woke=m_sleeping && !value;m_sleeping=value;
    if(woke){if(m_epoch && m_epoch->participants.size()>1)m_wakeJoin=true;wakePeers();}
}
bool CheckedCpuScheduler::cohortCanSkip() const
{
    if(!m_epoch || m_epoch->participants.size()==1)return true;
    for(const auto* peer:m_epoch->participants)
        if(!peer || !peer->m_active || !peer->m_idlePlanning || !peer->m_sleeping || peer->m_terminal ||
           peer->m_cancel.load(std::memory_order_acquire) || peer->m_inputWakePending.load(std::memory_order_acquire) ||
           (peer->m_board.boundaryPending && peer->m_board.boundaryPending()) ||
           lq_clock_budget(&peer->m_clock,static_cast<LqTime>(m_scheduler.nowNs()*1000)))return false;
    return true;
}
bool CheckedCpuScheduler::planIdle(uint64_t now,uint64_t horizon)
{
    LqCpuIdleState sample{};const int status=m_cpu.queryIdle(sample);
    if(status)throw std::runtime_error("checked idle deadline query refused: "+std::to_string(status));
    LqClock own{sample.own.now_ps,sample.own.denominator,sample.own.phase,sample.own.period_num};
    if(own.now_ps<0 || own.now_ps>LQ_TIME_NEVER-1-m_originPs)throw std::overflow_error("idle query clock range");
    if(m_epoch)own=serviceClock(sample.own);else own.now_ps+=m_originPs;
    if(sample.own.frequency_hz!=m_hz || lq_clock_compare(&own,&m_clock))throw std::runtime_error("idle query clock diverged");
    if(!sample.sleeping){sleeping(false);return false;}
    if(m_epoch && m_epoch->participants.size()>1 && lq_clock_budget(&m_clock,static_cast<LqTime>(now*1000))){
        // A native timer can consume zero cycles. Finish the accepted edge
        // behind the existing FIFO tail before considering a cohort skip.
        arm(now);return true;
    }
    // This is only a maximum bookkeeping interval, never a timer rounding or
    // input latency. Native/Core deadlines and external wakes take precedence.
    uint64_t next=std::min(horizon,now+std::min<uint64_t>(1000000,maximumNs-now));
    if(m_inputWakePending.load(std::memory_order_acquire))next=std::min(next,edgeNs(1));
    if(m_board.boundaryPending && m_board.boundaryPending())next=std::min(next,edgeNs(1));
    if(sample.deadline_ps!=LQ_TIME_NEVER){
        const auto offset=m_epoch?m_epoch->offsetPs:m_originPs;
        if(sample.deadline_ps<0 || (offset>0 && sample.deadline_ps>LQ_TIME_NEVER-1-offset) ||
           (offset<0 && sample.deadline_ps< -offset))throw std::overflow_error("idle deadline range");
        const auto due=sample.deadline_ps+offset;
        if(due<0)throw std::overflow_error("idle deadline precedes Core origin");
        if(m_epoch && m_epoch->participants.size()>1)horizon=std::min(horizon,static_cast<uint64_t>(due)/1000);
        next=std::min(next,edgeNs(std::max<uint64_t>(1,lq_clock_cycles_to(&m_clock,due))));
    }
    if(m_epoch && m_epoch->participants.size()>1){
        // A skipped interval cannot contain peer firmware or a producer/timer
        // boundary. Bring every halted clock close to that boundary first;
        // ordinary one-cycle stepping retains each core's IRQ admission phase.
        uint64_t margin=1;
        for(const auto* peer:m_epoch->participants)if(peer)
            margin=std::max(margin,peer->edgeNs(2)-peer->edgeNs(0)+1);
        if(!cohortCanSkip() || horizon<=now || horizon-now<=margin){arm(edgeNs(1));return true;}
        next=std::min(next,horizon-margin);
    }
    if(next<=now && horizon>now)throw std::overflow_error("checked idle timeline exhausted");
    if(m_epoch && m_epoch->participants.size()>1){
        const bool peerStillDue=std::any_of(m_epoch->participants.begin(),m_epoch->participants.end(),[&](const auto* peer){
            return peer && peer!=this && peer->m_active && peer->m_armedNs<=now;
        });
        if(!peerStillDue){
            // Peers already armed the next ordinary edge before this last
            // callback. Preserve that FIFO, including zero-cycle native work.
            for(auto* peer:m_epoch->participants)if(peer!=this){peer->arm(next);peer->m_idleWaiting=next>peer->edgeNs(1);}
            arm(next);m_idleWaiting=next>edgeNs(1);
            return true;
        }
    }
    arm(next);m_idleWaiting=next>edgeNs(1);return true;
}
int CheckedCpuScheduler::close()
{
    if(!m_scheduler.isCurrentThreadWorker())return -EPERM;
    if(m_active)return -EBUSY;
    return m_cpu.close();
}
int CheckedCpuScheduler::abort()
{
    if(!m_cpu.closed() && !m_scheduler.isCurrentThreadWorker())return -EPERM;
    m_live->store(false,std::memory_order_release);m_active=false;m_terminal=true;
    m_result.cancelled=true;m_cancel.store(true,std::memory_order_release);
    return m_cpu.closed()?0:m_cpu.close();
}
int CheckedCpuScheduler::setFrequency(uint64_t hz)
{
    if(!m_scheduler.isCurrentThreadWorker())return -EPERM;
    if(!m_active || m_terminal)return -EBUSY;
    if(edgeNs(0)!=m_scheduler.nowNs())return -EAGAIN;
    LqCpuClockState before{},after{};int status=m_cpu.clock(before);if(status)return status;
    LqClock native{before.now_ps,before.denominator,before.phase,before.period_num};LqTime edge=0;
    if(!lq_clock_edge(&native,0,&edge) || native.now_ps>LQ_TIME_NEVER-1-m_originPs)return -EPROTO;
    LqClock expected=m_epoch?serviceClock(before):native;
    if(!m_epoch)expected.now_ps+=m_originPs;
    if(lq_clock_compare(&expected,&m_clock))return -EPROTO;
    status=m_cpu.setFrequency(hz,after);
    if(status==-EAGAIN){
        // idle() may leave the native global clock short of the completed
        // CPU's fractional tail. A zero grant publishes that already elapsed
        // instant without executing or inventing another CPU cycle.
        LqCpuCheckedRun sync{};const int service=m_cpu.run(0,sync);
        if(auto error=m_cpu.takeCallbackFailure()){fail(-ECANCELED,error);return -ECANCELED;}
        if(service || !sync.has_stop || sync.time_status || sync.result.cycles || sync.result.instructions ||
           (sync.result.stop!=LQ_STOP_BUDGET && sync.result.stop!=LQ_STOP_EXIT && sync.result.stop!=LQ_STOP_SLEEP)){
            m_result.hasStop=sync.has_stop;m_result.nativeService=sync.native_service;
            if(sync.has_stop)m_result.stop=sync.result.stop;
            const int error=service?service:sync.time_status?sync.time_status:-EPROTO;fail(error);return error;
        }
        status=m_cpu.setFrequency(hz,after);
    }
    if(status)return status;
    LqClock changed{after.now_ps,after.denominator,after.phase,after.period_num},period=changed,reference{};
    period.now_ps=0;period.phase=0;
    uint64_t counter=0;
    const bool valid=after.frequency_hz==hz && lq_clock_edge(&changed,0,&edge) &&
        lq_clock_compare(&native,&changed)==0 && lq_clock_init(&reference,0,hz) &&
        lq_clock_advance(&period,1) && lq_clock_advance(&reference,1) && lq_clock_compare(&period,&reference)==0 &&
        !m_cpu.cycles(counter) && counter==m_result.cycles;
    if(!valid){fail(-EPROTO);return -EPROTO;}
    if(m_epoch)changed=serviceClock(after);else changed.now_ps+=m_originPs;
    m_clock=changed;m_hz=hz;
    m_position->store(edgeNs(0),std::memory_order_release);
    arm(edgeNs(0));return 0;
}
uint64_t CheckedCpuScheduler::edgeNs(uint64_t cycles) const
{
    LqTime ps=0;
    if(!lq_clock_edge(&m_clock,cycles,&ps))throw std::overflow_error("checked CPU clock edge overflow");
    // Both ceil operations are exact and bounded by the signed ps domain.
    return static_cast<uint64_t>(ps)/1000+(ps%1000!=0);
}
void CheckedCpuScheduler::arm(uint64_t ns)
{m_idleWaiting=false;m_armedNs=std::max(ns,m_scheduler.nowNs());m_scheduler.setTimer(m_timer,m_armedNs,LockstepSync::Quiet,++m_version);}
int CheckedCpuScheduler::runNative(uint64_t budget,LqCpuCheckedRun& run)
{
    if(!m_scheduler.profilingEnabled())return m_cpu.run(budget,run);
    const auto start=std::chrono::steady_clock::now();
    const int status=m_cpu.run(budget,run);
    const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();
    ++m_result.profiledRunCalls;
    if(elapsed>0 && static_cast<uint64_t>(elapsed)<=UINT64_MAX-m_result.profiledRunNanoseconds)
        m_result.profiledRunNanoseconds+=static_cast<uint64_t>(elapsed);
    m_profiledRunCalls.store(m_result.profiledRunCalls,std::memory_order_relaxed);
    m_profiledRunNanoseconds.store(m_result.profiledRunNanoseconds,std::memory_order_relaxed);
    return status;
}
void CheckedCpuScheduler::fail(int status,std::exception_ptr error)
{
    m_result.status=status;m_result.exception=error;m_terminal=true;
}
void CheckedCpuScheduler::commit(uint64_t ns,std::function<void()> action,CommitKind kind,
    const simulation::InputDomain::Lease* lease)
{
    if(m_scheduler.profilingEnabled()){
        m_profiledScheduledCommits.fetch_add(1,std::memory_order_relaxed);
        switch(kind){
        case CommitKind::MmioRead:m_profiledMmioReadCommits.fetch_add(1,std::memory_order_relaxed);break;
        case CommitKind::MmioWrite:m_profiledMmioWriteCommits.fetch_add(1,std::memory_order_relaxed);break;
        case CommitKind::AfterAdvance:m_profiledAfterAdvanceCommits.fetch_add(1,std::memory_order_relaxed);break;
        case CommitKind::StagedWrite:
            m_profiledStagedWriteCommits.fetch_add(1,std::memory_order_relaxed);
            m_profiledStagedWriteSourceComponent.store(m_board.componentIndex,std::memory_order_relaxed);
            if(m_profiledHasStagedWriteTimestamp && m_profiledLastStagedWriteTimestamp==ns)
                m_profiledStagedWritesSharingTimestamp.fetch_add(1,std::memory_order_relaxed);
            else m_profiledStagedWriteTimestampGroups.fetch_add(1,std::memory_order_relaxed);
            m_profiledHasStagedWriteTimestamp=true;
            m_profiledLastStagedWriteTimestamp=ns;
            if(m_scheduler.nextEventIsTimerSnapshot() && m_scheduler.nextEventSnapshotNs()==ns)
                m_profiledStagedWritesAtNextTimer.fetch_add(1,std::memory_order_relaxed);
            {
                const uint64_t timerNs=m_scheduler.nextQueuedTimerTimeNs();
                if(timerNs==ns)m_profiledStagedWritesWithTimerAtTimestamp.fetch_add(1,std::memory_order_relaxed);
                if(timerNs!=UINT64_MAX) {
                    const uint64_t distance=timerNs>ns?timerNs-ns:ns-timerNs;
                    if(timerNs<ns)m_profiledStagedWritesTimerBefore.fetch_add(1,std::memory_order_relaxed);
                    else if(timerNs>ns)m_profiledStagedWritesTimerAfter.fetch_add(1,std::memory_order_relaxed);
                    if(distance<=100)m_profiledStagedWritesTimerWithin100Ns.fetch_add(1,std::memory_order_relaxed);
                    if(distance<=1000)m_profiledStagedWritesTimerWithin1000Ns.fetch_add(1,std::memory_order_relaxed);
                }
            }
            break;
        }
    }
    const std::weak_ptr<std::atomic<bool>> live=m_live;
    auto callback=[this,live,action=std::move(action)]{
        const auto state=live.lock();if(!state || !state->load(std::memory_order_acquire))return;
        try{action();}catch(...){fail(-ECANCELED,std::current_exception());}
    };
    if(lease && lease->ownedByCurrentThread() && ns<=lease->deadlineNs())
        m_scheduler.scheduleAtInWindowFromComponent(*lease,ns,m_board.componentIndex,std::move(callback));
    else m_scheduler.scheduleAtFromComponent(ns,m_board.componentIndex,std::move(callback));
}
void CheckedCpuScheduler::account(uint64_t elapsed,uint64_t instructions,uint64_t budget,bool wakeJoin)
{
    if(elapsed>budget || instructions>elapsed || elapsed>UINT64_MAX-m_result.cycles ||
       instructions>UINT64_MAX-m_result.instructions)throw std::runtime_error("invalid checked CPU accounting");
    LqClock next=m_clock;
    if(!lq_clock_advance(&next,elapsed))throw std::overflow_error("checked CPU clock advance overflow");
    m_clock=next;m_result.cycles+=elapsed;m_result.instructions+=instructions;
    m_position->store(edgeNs(0),std::memory_order_release);
    if(!m_epoch) {
        uint64_t native=0;
        if(m_cpu.cycles(native) || native!=m_result.cycles)throw std::runtime_error("checked CPU counter diverged");
    } else {
        // The coherent service sample already reads this binding's absolute
        // counter, together with its clocks and generation. A separate cycles
        // dispatch reads the same native value without strengthening that
        // transaction; exclusive backends still need their counter query.
        LqCpuServiceTimeSample sample{};int status=m_epoch->service->sampleTime(m_core,sample);
        if(status || sample.struct_size<sizeof(sample) || sample.core_index!=m_core || sample.bound!=1 || sample.reserved ||
           sample.generation!=m_generation || sample.session_cycles!=m_result.cycles)
            throw std::runtime_error("checked service binding diverged");
        const auto own=serviceClock(sample.own);
        if(wakeJoin && lq_clock_compare(&own,&m_clock)>0) {
            const auto global=serviceClock(sample.global);
            if(lq_clock_compare(&own,&global)>0)throw std::runtime_error("checked service idle wake exceeded global time");
            m_clock=own;++m_result.rejoins;
            if(edgeNs(0)>m_scheduler.nowNs())throw std::runtime_error("checked service idle wake exceeded accepted Core time");
            m_position->store(edgeNs(0),std::memory_order_release);
        }
        if(lq_clock_compare(&own,&m_clock))throw std::runtime_error("checked service clock diverged: own="+std::to_string(own.now_ps)+" tracked="+std::to_string(m_clock.now_ps));
    }
    m_stalls=elapsed?0:m_stalls+1;
    if(m_stalls>16)throw std::runtime_error("checked CPU made no progress");
    if(elapsed && edgeNs(0)>=m_scheduler.nowNs() && m_board.afterAdvance && (!m_board.boundaryPending || m_board.boundaryPending())){
        const auto at=edgeNs(0);commit(at,[this,at]{m_board.afterAdvance(at);},CommitKind::AfterAdvance);
    }
}
void CheckedCpuScheduler::complete()
{
    m_active=false;m_stagedWrites.clear();
    try{m_stopped(m_result);}catch(...){m_result.status=-ECANCELED;m_result.exception=std::current_exception();m_scheduler.pause();}
}
void CheckedCpuScheduler::pump() noexcept
{
    try{step();}
    catch(...){
        fail(-ECANCELED,std::current_exception());
        // A checked failure after execution must not retire the board before
        // already queued MMIO commits reach its accounted completion edge.
        try{
            const auto edge=edgeNs(0),now=m_scheduler.nowNs();
            if(edge>now || m_scheduler.nextLoudEventSnapshotNs()<=now){arm(edge);return;}
        }catch(...){}
        complete();
    }
}
void CheckedCpuScheduler::step()
{
    if(!m_active)return;
    if(!m_scheduler.isCurrentThreadWorker())throw std::logic_error("checked CPU pump lost its owner");
    if(m_stepPlanning){stepPlanned();return;}
    const uint64_t now=m_scheduler.nowNs();
    if(edgeNs(0)>now){arm(edgeNs(0));return;}
    // Drain every same-time input/commit first, even events scheduled after
    // this quiet timer was queued. The next pump goes behind their FIFO tail.
    const uint64_t horizon=m_discreteAdmission?m_scheduler.nextEventSnapshotNs():m_scheduler.nextLoudEventSnapshotNs();
    if(horizon<=now){arm(now);return;}
    if(m_cancel.load(std::memory_order_acquire)){m_result.cancelled=true;m_terminal=true;}
    if(m_terminal){complete();return;}
    // ABI 1 has no empty admission interval: cycle zero is admissible at its
    // first completion edge, not at the starting instant. Thereafter a bound
    // below the current counter can refuse every upcoming host access.
    if(m_discreteAdmission && !m_result.cycles && edgeNs(1)>now){arm(std::min(horizon,edgeNs(1)));return;}
    const bool plannedIdle=m_idlePlanning && m_sleeping;
    const bool plannedCohort=plannedIdle && m_epoch && m_epoch->participants.size()>1;
    if(plannedIdle){
        if(now>maximumNs)throw std::overflow_error("checked idle timeline exhausted");
        // Catch up sleeping time BEFORE publishing inputs that arrived at
        // this accepted Core instant. External writers queue those IRQs.
        const uint64_t available=lq_clock_budget(&m_clock,static_cast<LqTime>(now*1000));
        const bool atGrid=edgeNs(available)==now;
        const uint64_t elapsed=atGrid && available?available-1:available;
        if(elapsed){LqCpuIdleResult idle{};const int status=m_cpu.idle(elapsed,idle);
            if(status)throw std::runtime_error("checked idle catch-up refused: "+std::to_string(status));
            account(idle.cycles,0,elapsed,plannedCohort && idle.wakeup);sleeping(!idle.wakeup);
            m_wakeJoin=plannedCohort && idle.wakeup;
            // A peer can dispatch a shared native timer while this halted
            // core still has an older own clock. Rejoin completed global time
            // before exposing the wake; no guest cycles/instructions are added.
            if(idle.wakeup && edgeNs(0)<now){
                if(plannedCohort)joinServiceWake();
                if(edgeNs(0)<now && (!plannedCohort || edgeNs(1)<=now))throw std::runtime_error("idle wake preceded its accepted boundary: own="+
                    std::to_string(edgeNs(0))+" accepted="+std::to_string(now)+" core="+std::to_string(m_core));
            }}
        // Preserve the existing IRQ admission grid. A producer deadline
        // between CPU edges is observed at the next completed CPU edge.
        if(!atGrid){arm(edgeNs(1));return;}
    }
    if(m_board.afterAdvance && m_board.boundaryPending && m_board.boundaryPending() && edgeNs(0)==now)
        m_board.afterAdvance(now);
    if(m_epoch && m_epoch->participants.size()>1 && m_sleeping &&
       m_inputWakePending.load(std::memory_order_acquire) &&
       lq_clock_budget(&m_clock,static_cast<LqTime>(now*1000))){
        // Publish accepted input wakes for the cohort before executing the
        // first awakened core. Otherwise that core can advance native global
        // time while a peer with a queued IRQ is still considered halted;
        // the peer then rejoins one instruction late. Catch-up above precedes
        // publication, and this same-time FIFO turn executes no guest cycle.
        if(m_board.beforeRun)m_board.beforeRun(now);
        m_inputWakePending.store(false,std::memory_order_release);
        m_inputReadyNs=now;
        arm(now);return;
    }
    if(plannedIdle){
        const uint64_t remaining=lq_clock_budget(&m_clock,static_cast<LqTime>(now*1000));
        if(remaining){
            if(m_board.beforeRun)m_board.beforeRun(now);
            m_inputWakePending.store(false,std::memory_order_release);
            // The final cycle belongs to an external IRQ's first guest
            // instruction when work is pending; otherwise it is still idle.
            if(m_sleeping){LqCpuIdleResult idle{};const int status=m_cpu.idle(remaining,idle);
                if(status==-EAGAIN){sleeping(false);m_wakeJoin=plannedCohort;}
                else {if(status)throw std::runtime_error("checked final idle cycle refused: "+std::to_string(status));
                    account(idle.cycles,0,remaining,plannedCohort && idle.wakeup);sleeping(!idle.wakeup);m_wakeJoin=plannedCohort && idle.wakeup;}}
        }
        if(m_sleeping && planIdle(now,m_scheduler.nextLoudEventSnapshotNs()))return;
    }
    // A Core event at ceil(ps/1000) runs before the settled CPU timer there.
    // Comparing only the fractional native ps would admit that last unit too
    // early at e.g. 12 MHz. Discrete admission excludes the entire event ns.
    const LqTime deadline=horizon>maximumNs?LQ_TIME_NEVER-1:static_cast<LqTime>((horizon-(m_discreteAdmission?1:0))*1000);
    if(m_continuous && now>maximumNs)throw std::overflow_error("checked CPU timeline exhausted");
    // Continuous sources may change at every accepted solver step. The
    // one-instruction path remains the fallback unless every active producer
    // publishes a closed Scheduler window and the provider supports admitted
    // MMIO; then the native quantum is bounded by that window.
    uint64_t budget=m_continuous?std::min<uint64_t>(1,lq_clock_budget(&m_clock,static_cast<LqTime>(now*1000))):
        std::min(m_maximum,(m_sleeping || m_discreteAdmission)?lq_clock_budget(&m_clock,deadline):lq_clock_budget_before(&m_clock,deadline));
    if(!budget){
        if(m_continuous){arm(std::min(horizon,edgeNs(1)));return;}
        if(horizon>maximumNs)throw std::overflow_error("checked CPU timeline exhausted");
        arm(horizon);return;
    }
    simulation::Scheduler::AcceptedExecutionWindow executionWindow{};
    if(!plannedIdle){
        if(m_board.beforeRun)m_board.beforeRun(now);
        m_inputWakePending.store(false,std::memory_order_release);
    }
    if(m_sleeping){
        LqCpuIdleResult idle{};const int status=m_cpu.idle(budget,idle);
        if(!status){account(idle.cycles,0,budget,m_epoch && idle.wakeup);sleeping(!idle.wakeup);m_wakeJoin=m_epoch && idle.wakeup;arm(edgeNs(0));return;}
        if(status!=-EAGAIN){fail(status);complete();return;}
        // An IRQ or a pending host/internal exit can invalidate the idle
        // precondition. Let run consume it without inventing idle cycles.
        sleeping(false);
        m_wakeJoin=static_cast<bool>(m_epoch);
        budget=m_continuous?std::min<uint64_t>(1,lq_clock_budget(&m_clock,static_cast<LqTime>(now*1000))):
            std::min(m_maximum,m_discreteAdmission?lq_clock_budget(&m_clock,deadline):lq_clock_budget_before(&m_clock,deadline));
        if(!budget){arm(horizon);return;}
    }
    if(m_epoch && m_inputReadyNs==now){
        // A simultaneous external wake admits the first guest unit in core
        // index order, after every due peer published its inputs. Keep that
        // order through zero-unit native exits as well as idle on/off.
        for(const auto* peer:m_epoch->participants)if(peer && peer!=this && peer->m_active){
            const bool pending=peer->m_sleeping && peer->m_inputWakePending.load(std::memory_order_acquire) && peer->edgeNs(1)<=now;
            if(pending || (peer->m_core<m_core && peer->m_inputReadyNs==now)){arm(now);return;}
        }
    }
    if(m_wakeJoin) {
        joinServiceWake();
        budget=std::min<uint64_t>(1,lq_clock_budget(&m_clock,static_cast<LqTime>(now*1000)));
        if(!budget){arm(std::min(horizon,edgeNs(1)));return;}
    }
    if(!plannedIdle && m_continuous && m_cpu.supportsIoAdmission()){
        const bool collectWindowProfile=m_scheduler.profilingEnabled();
        if(m_board.prepareWindow)m_board.prepareWindow(now);
        if(horizon>now && m_inputProducer)(void)m_inputProducer->publish(now,horizon);
        executionWindow=m_scheduler.reserveExecutionWindow(horizon,[this]{(void)m_cpu.requestExit();});
        if(m_result.windowAttempts!=UINT64_MAX)++m_result.windowAttempts;
        if(collectWindowProfile){
            m_profiledWindowAttempts.store(m_result.windowAttempts,std::memory_order_relaxed);
            const auto reasons=executionWindow.capReasons;
            if(reasons&simulation::Scheduler::WindowCapQueuedEvent)m_profiledWindowEventCaps.fetch_add(1,std::memory_order_relaxed);
            if(reasons&simulation::Scheduler::WindowCapRunUntil)m_profiledWindowRunUntilCaps.fetch_add(1,std::memory_order_relaxed);
            if(reasons&simulation::Scheduler::WindowCapMaximumStep)m_profiledWindowStepCaps.fetch_add(1,std::memory_order_relaxed);
            if(reasons&simulation::Scheduler::WindowCapPacingLimit)m_profiledWindowPacingCaps.fetch_add(1,std::memory_order_relaxed);
            if(reasons&simulation::Scheduler::WindowCapExactLimit)m_profiledWindowExactCaps.fetch_add(1,std::memory_order_relaxed);
            if(reasons&simulation::Scheduler::WindowCapConsumer)m_profiledWindowConsumerCaps.fetch_add(1,std::memory_order_relaxed);
            if(reasons&simulation::Scheduler::WindowCapProducer)m_profiledWindowProducerCaps.fetch_add(1,std::memory_order_relaxed);
            if(reasons&simulation::Scheduler::WindowCapQuietEvent)m_profiledWindowQuietEventCaps.fetch_add(1,std::memory_order_relaxed);
            if(executionWindow.deadlineNs!=UINT64_MAX){
                if(executionWindow.loudEventIsTimer)m_profiledWindowEventTimers.fetch_add(1,std::memory_order_relaxed);
                else {
                    m_profiledWindowEventCallbacks.fetch_add(1,std::memory_order_relaxed);
                    switch(executionWindow.loudEventOrigin){
                    case simulation::EventQueue::Origin::ScheduleAt:m_profiledWindowScheduleAtCallbacks.fetch_add(1,std::memory_order_relaxed);break;
                    case simulation::EventQueue::Origin::ScheduleAtInWindow:m_profiledWindowScheduleAtInWindowCallbacks.fetch_add(1,std::memory_order_relaxed);break;
                    case simulation::EventQueue::Origin::ScheduleEvent:m_profiledWindowScheduleEventCallbacks.fetch_add(1,std::memory_order_relaxed);break;
                    case simulation::EventQueue::Origin::ScheduleEventUnlocked:m_profiledWindowUnlockedCallbacks.fetch_add(1,std::memory_order_relaxed);break;
                    case simulation::EventQueue::Origin::ComponentCallback:m_profiledWindowComponentCallbacks.fetch_add(1,std::memory_order_relaxed);break;
                    default:break;
                    }
                    if(executionWindow.loudEventComponent!=UINT32_MAX)
                        m_profiledWindowAttributedCallbacks.fetch_add(1,std::memory_order_relaxed);
                    m_profiledLastWindowCallbackComponent.store(executionWindow.loudEventComponent,std::memory_order_relaxed);
                }
                if(executionWindow.loudEventIsHard)m_profiledWindowHardEvents.fetch_add(1,std::memory_order_relaxed);
                else m_profiledWindowSoftEvents.fetch_add(1,std::memory_order_relaxed);
                if(executionWindow.loudEventAfterSettled)m_profiledWindowAfterSettledEvents.fetch_add(1,std::memory_order_relaxed);
                m_profiledLastWindowEventComponent.store(executionWindow.loudEventComponent,std::memory_order_relaxed);
            }
        }
        m_result.windowRequiredKinds|=executionWindow.inputs.requiredKinds;
        m_result.windowMissingKinds|=executionWindow.inputs.missingKinds;
        if(!executionWindow && m_result.windowRefusals!=UINT64_MAX){
            ++m_result.windowRefusals;
            if(collectWindowProfile)m_profiledWindowRefusals.store(m_result.windowRefusals,std::memory_order_relaxed);
        }
        if(executionWindow && executionWindow.deadlineNs>now){
            const uint64_t exclusiveNs=executionWindow.deadlineNs-1;
            if(exclusiveNs<=maximumNs){
                const uint64_t admitted=std::min(m_maximum,lq_clock_budget(&m_clock,static_cast<LqTime>(exclusiveNs*1000)));
                if(admitted>1){budget=admitted;m_windowedBatch=true;}
            }
        }
        if(!m_windowedBatch)executionWindow.lease.close();
    }
    LqCpuCheckedRun run{};LqCpuIoAdmissionState admission{};int status;
    for(;;){
        m_mmioThisRun=false;
        const bool profile=m_scheduler.profilingEnabled();
        const auto admittedStart=profile?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
        const auto nativeBefore=m_result.profiledRunNanoseconds;
        status=(m_discreteAdmission || m_windowedBatch)?runAdmitted(budget,run,admission):runNative(budget,run);
        if(profile && !run.result.cycles && !run.result.instructions)
            m_profiledZeroUnitRuns.fetch_add(1,std::memory_order_relaxed);
        if(profile && (m_discreteAdmission || m_windowedBatch)){
            const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-admittedStart).count();
            const auto total=elapsed>0?static_cast<uint64_t>(elapsed):0;
            const auto native=m_result.profiledRunNanoseconds-nativeBefore;
            if(total>native && total-native<=UINT64_MAX-m_result.profiledAdmissionNanoseconds){
                m_result.profiledAdmissionNanoseconds+=total-native;
                m_profiledAdmissionNanoseconds.store(m_result.profiledAdmissionNanoseconds,std::memory_order_relaxed);
            }
        }
        if(status<0){settleStagedWrites(admission,true);m_windowedBatch=false;executionWindow.lease.close();fail(status);complete();return;}
        account(run.result.cycles,run.result.instructions,budget);
        if(m_windowedBatch && run.result.cycles){
            if(m_result.windowedBatches!=UINT64_MAX)++m_result.windowedBatches;
            m_result.windowedCycles=run.result.cycles>UINT64_MAX-m_result.windowedCycles?
                UINT64_MAX:m_result.windowedCycles+run.result.cycles;
            if(m_scheduler.profilingEnabled()){
                m_profiledWindowedBatches.store(m_result.windowedBatches,std::memory_order_relaxed);
                m_profiledWindowedCycles.store(m_result.windowedCycles,std::memory_order_relaxed);
            }
        }
        const bool serviceFrontier=status==LQ_CPU_RUN_SERVICE && !run.has_stop && !run.result.cycles &&
            !run.result.instructions && !run.time_status;
        settleStagedWrites(admission,(status && !serviceFrontier) || (!run.has_stop && !serviceFrontier) ||
            run.time_status || admission.error,&executionWindow.lease);
        if(profile){
            m_profiledGuestCycles.store(m_result.cycles,std::memory_order_relaxed);
            m_profiledGuestInstructions.store(m_result.instructions,std::memory_order_relaxed);
        }
        // Native bookkeeping can return EXIT without a guest unit or I/O.
        // Retain this logical FIFO turn rather than letting a peer execute
        // first because of an otherwise unobservable host exit. account()
        // verifies the native clock/counter and bounds consecutive stalls.
        // Real service frontiers still yield; pending input/owner work must
        // settle before any further guest execution at this accepted instant.
        if(status || !run.has_stop || run.time_status || run.result.stop!=LQ_STOP_EXIT ||
           run.result.cycles || run.result.instructions || m_mmioThisRun || (admission.flags&LQ_CPU_IO_ADMISSION_DEFERRED) ||
           m_cancel.load(std::memory_order_acquire) || m_inputWakePending.load(std::memory_order_acquire) ||
           m_scheduler.cpuBoundaryPending() || m_scheduler.nextLoudEventSnapshotNs()<=now)break;
        if(auto error=m_cpu.takeCallbackFailure()){fail(-ECANCELED,error);break;}
        ++m_result.nativeRetries;
        if(profile)m_profiledNativeRetries.store(m_result.nativeRetries,std::memory_order_relaxed);
    }
    if(run.result.cycles)m_inputReadyNs=UINT64_MAX;
    m_wakeJoin=false;
    m_result.hasStop=run.has_stop;m_result.nativeService=run.native_service;
    if(run.has_stop)m_result.stop=run.result.stop;
    if(auto error=m_cpu.takeCallbackFailure())fail(-ECANCELED,error);
    else if(m_epoch && status==LQ_CPU_RUN_SERVICE && run.native_service==LQ_CPU_SERVICE_FRONTIER && !run.has_stop &&
            !run.result.cycles && !run.result.instructions && !run.time_status){
        m_windowedBatch=false;executionWindow.lease.close();arm(now);return;
    }
    else if(status || !run.has_stop || run.time_status)fail(run.time_status?run.time_status:status?status:-EPROTO);
    else if(run.result.stop==LQ_STOP_SLEEP)sleeping(true);
    else if(run.result.stop!=LQ_STOP_EXIT && run.result.stop!=LQ_STOP_BUDGET)m_terminal=true;
    if((m_discreteAdmission || m_windowedBatch) && (admission.flags&LQ_CPU_IO_ADMISSION_DEFERRED) && !m_terminal){
        if(!run.has_stop || run.result.stop!=LQ_STOP_EXIT || m_mmioThisRun || admission.cycle!=m_result.cycles)
            throw std::runtime_error("checked deferred MMIO receipt diverged");
        // The denied instruction has not executed. Settle its completion
        // edge before allowing its read-to-clear/write effects to happen.
        m_windowedBatch=false;executionWindow.lease.close();arm(edgeNs(1));return;
    }
    // The retained same-time pump normally observes no available cycle and
    // rearms at the next edge. Do not elide it when it can drain a commit,
    // apply a clock boundary, retire, catch up time, or coordinate peers.
    // A one-core epoch has no peer FIFO/frontier to coordinate here; its
    // native clock and binding were still checked by account().
    // Quiet observers also retain their FIFO position before the next edge.
    // Planned AVR instructions retain their separate admission/completion path.
    const auto completedEdge=edgeNs(0);
    if(m_skipEmptyPump && m_continuous && (!m_epoch || m_epoch->participants.size()==1) && !m_terminal && !m_result.status &&
       !status && run.has_stop && run.result.cycles && run.result.stop==LQ_STOP_BUDGET &&
       completedEdge==now && m_scheduler.nextEventSnapshotNs()>now &&
       (!m_board.boundaryPending || !m_board.boundaryPending())){
        m_windowedBatch=false;executionWindow.lease.close();arm(edgeNs(1));
    } else {m_windowedBatch=false;executionWindow.lease.close();arm(completedEdge);}
}
void CheckedCpuScheduler::settleStagedWrites(const LqCpuIoAdmissionState& admission,bool failed,
    const simulation::InputDomain::Lease* lease)
{
    if(failed){m_stagedWrites.clear();return;}
    auto next=m_stagedWrites.begin();
    for(auto current=m_stagedWrites.begin();current!=m_stagedWrites.end();++current){
        // A deferred access restores its complete guest instruction. Discard
        // every staged write from that same cycle before the instruction retries.
        if((admission.flags&LQ_CPU_IO_ADMISSION_DEFERRED) && current->cycle==admission.cycle)continue;
        if(current->cycle<m_result.cycles){commit(current->ns,std::move(current->action),CommitKind::StagedWrite,lease);continue;}
        if(next!=current)*next=std::move(*current);++next;
    }
    m_stagedWrites.erase(next,m_stagedWrites.end());
}
int CheckedCpuScheduler::runAdmitted(uint64_t budget,LqCpuCheckedRun& run,LqCpuIoAdmissionState& report)
{
    const auto now=m_scheduler.nowNs();
    if(now>maximumNs)throw std::overflow_error("checked admission timeline exhausted");
    const uint64_t accepted=lq_clock_budget(&m_clock,static_cast<LqTime>(now*1000));
    if(!accepted && !m_result.cycles)throw std::logic_error("checked admission has no accepted first edge");
    if(accepted>UINT64_MAX-m_result.cycles || budget>UINT64_MAX-m_result.cycles)
        throw std::overflow_error("checked admission counter overflow");
    const uint64_t readAllowed=m_result.cycles+accepted-1;
    const uint64_t writeAllowed=m_result.cycles+budget;
    LqCpuIoAdmissionState state{};int status=0;
    if(m_atomicAdmission && m_admissionRevisionValid){
        state.generation=m_admissionGeneration;state.revision=m_admissionRevision;
    }else{
        status=m_cpu.ioAdmission(state);
        if(status)throw std::runtime_error("checked admission query refused: "+std::to_string(status));
    }
    LqCpuIoAdmissionConfig config{state.generation,state.revision,readAllowed,writeAllowed,1,0};
    if(m_atomicAdmission){
        const bool profile=m_scheduler.profilingEnabled();
        const auto started=profile?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
        status=m_cpu.runAdmitted(config,budget,run,report);
        if(profile){const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count();
            ++m_result.profiledRunCalls;
            if(elapsed>0 && static_cast<uint64_t>(elapsed)<=UINT64_MAX-m_result.profiledRunNanoseconds)
                m_result.profiledRunNanoseconds+=static_cast<uint64_t>(elapsed);
            m_profiledRunCalls.store(m_result.profiledRunCalls,std::memory_order_relaxed);
            m_profiledRunNanoseconds.store(m_result.profiledRunNanoseconds,std::memory_order_relaxed);}
        if(status<0 || report.error)throw std::runtime_error("checked atomic admission/run refused: "+std::to_string(status?status:report.error));
        m_admissionGeneration=report.generation;m_admissionRevision=report.revision;m_admissionRevisionValid=true;
        return status;
    }
    status=m_cpu.configureIoAdmission(config,state);
    if(status)throw std::runtime_error("checked admission configure refused: "+std::to_string(status));
    status=runNative(budget,run);
    const int receipt=m_cpu.ioAdmission(report);
    // Disable before returning to board callbacks, invalidation or clock
    // transactions. A run never changes generation/revision, even on failure.
    config={state.generation,state.revision,readAllowed,writeAllowed,0,0};
    const int disabled=m_cpu.configureIoAdmission(config,state);
    if(receipt || disabled || report.error)throw std::runtime_error("checked admission receipt/disable refused: "+
        std::to_string(receipt?receipt:disabled?disabled:report.error));
    return status;
}
void CheckedCpuScheduler::stepPlanned()
{
    const uint64_t now=m_scheduler.nowNs();
    if(m_scheduler.nextLoudEventSnapshotNs()<=now){arm(now);return;}
    if(m_cancel.load(std::memory_order_acquire)){
        if(m_planPending){const int status=m_cpu.cancelStep(m_plan.token);if(status)throw std::runtime_error("checked instruction cancellation refused");m_planPending=false;}
        m_result.cancelled=true;m_terminal=true;
    }
    if(m_terminal){complete();return;}
    if(m_planPending){
        const auto completion=edgeNs(m_plan.cycles);
        if(completion>now){arm(completion);return;}
        if(completion!=now)throw std::logic_error("checked instruction missed its accepted completion edge");
        if(m_board.beforeRun)m_board.beforeRun(now);
        m_inputWakePending.store(false,std::memory_order_release);
        if(m_cancel.load(std::memory_order_acquire)){arm(now);return;}
        LqCpuCheckedRun run{};const int status=m_cpu.finishStep(m_plan.token,run);
        if(status<0){fail(status);complete();return;}
        m_planPending=false;
        account(run.result.cycles,run.result.instructions,m_plan.cycles);
        m_result.hasStop=run.has_stop;m_result.nativeService=run.native_service;
        if(run.has_stop)m_result.stop=run.result.stop;
        if(auto error=m_cpu.takeCallbackFailure())fail(-ECANCELED,error);
        else if(status || !run.has_stop || run.time_status)fail(run.time_status?run.time_status:status?status:-EPROTO);
        else if(run.result.instructions>1)fail(-EPROTO);
        else if(run.result.cycles!=m_plan.cycles){
            if(!run.result.cycles && run.result.stop==LQ_STOP_EXIT){m_result.cancelled=true;m_terminal=true;}
            else fail(-EPROTO);
        }else if(run.result.stop!=LQ_STOP_EXIT && run.result.stop!=LQ_STOP_BUDGET)m_terminal=true;
        if(!m_result.status && run.has_stop && run.result.cycles && run.result.cycles==m_plan.cycles && m_board.acceptedInterrupt){
            uint32_t line=LQ_CPU_STEP_NO_IRQ;
            const int receipt=m_cpu.completedStepIrq(m_plan.token,line);
            if(receipt)throw std::runtime_error("checked interrupt receipt refused: "+std::to_string(receipt));
            if(line!=LQ_CPU_STEP_NO_IRQ)m_board.acceptedInterrupt(line,now);
        }
        arm(now);return;
    }
    if(edgeNs(0)!=now)throw std::logic_error("checked instruction start left its accepted boundary");
    if(m_board.afterAdvance && m_board.boundaryPending && m_board.boundaryPending())m_board.afterAdvance(now);
    if(m_board.beforeRun)m_board.beforeRun(now);
    m_inputWakePending.store(false,std::memory_order_release);
    if(m_cancel.load(std::memory_order_acquire)){arm(now);return;}
    LqCpuStepPlan plan{};const int status=m_cpu.beginStep(plan);
    if(status){fail(status);complete();return;}
    if(!plan.token || plan.start_cycles!=m_result.cycles)throw std::runtime_error("checked instruction plan counter/token diverged");
    m_plan=plan;m_planPending=true;arm(edgeNs(plan.cycles));
}
}
