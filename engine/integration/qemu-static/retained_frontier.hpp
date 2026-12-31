// Private static single-MCU experiment, never a general future-time lease.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "native_frontier_probe.hpp"
#include "retained_block.h"
namespace retained_frontier {
using native_frontier_probe::CheckedCpuSession;
using native_frontier_probe::Scheduler;
struct State {
    LqRetainedReceipt capsule{};
    LqCpuCheckedRun run{};
    uint64_t calls=0,sealed=0,applied=0,discarded=0,refused=0;
    void discard(CheckedCpuSession& cpu) {
        if(!capsule.token)return;
        LqRetainedReceipt out{};
        if(cpu.retainedResult(LQ_RETAIN_DISCARD,capsule.token,0,out))throw std::runtime_error("retained fixture discard failed");
        capsule={};++discarded;
    }
    ~State(){std::fprintf(stderr,"retainedFrontier={\"calls\":%llu,\"sealed\":%llu,\"applied\":%llu,\"discarded\":%llu,\"refused\":%llu}\n",
        (unsigned long long)calls,(unsigned long long)sealed,(unsigned long long)applied,(unsigned long long)discarded,(unsigned long long)refused);}
    uint64_t plan(Scheduler& scheduler,CheckedCpuSession& cpu,uint64_t maximum) {
        if(maximum<=1 || !cpu.supportsCheckpointPrefix())return 0;
        if(capsule.token)throw std::logic_error("retained fixture double plan");
        ++calls;
        struct Scope {LqCpuCheckpointState opened{};lasecsimul::simulation::AcceptedAccessPermit permit;};
        auto scope=std::make_shared<Scope>();
        const auto token=scheduler.guardSpeculation([scope,&cpu]{
            if(!scope->opened.token)return;
            LqCpuCheckpointResolution abort{sizeof(abort),0,scope->opened.generation,scope->opened.token,0};LqCpuCheckpointState state{};
            if(cpu.resolveCheckpoint(abort,state,&scope->permit))throw std::runtime_error("retained fixture abort failed");
            scope->opened.token=0;
        });
        uint64_t completed=0,instructions=0;bool retired=false;
        try {
            auto poll=scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);
            scope->permit=scheduler.speculationAccessPermit(token);
            LqCpuCheckpointState origin{};
            if(cpu.checkpoint(origin,&scope->permit))throw std::runtime_error("retained fixture origin query failed");
            LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,origin.generation,16*1024*1024,0,0};
            int status=cpu.beginCheckpointPrefix(config,scope->opened,&scope->permit);
            if(status){++refused;scheduler.rollbackSpeculation(token);return 0;}
            maximum=std::min(maximum,scope->opened.maximum_cycles);run={};
            for(unsigned retries=0;completed<maximum && !poll.cancelled();++retries){
                if(retries>=64)break;
                LqCpuCheckedRun next{};const auto grant=maximum-completed;
                status=cpu.run(grant,next,&scope->permit);
                if(status || !next.has_stop || next.time_status || next.result.cycles>grant || next.result.instructions>next.result.cycles)
                    throw std::runtime_error("retained fixture private run failed");
                completed+=next.result.cycles;instructions+=next.result.instructions;run=next;
                LqCpuCheckpointState live{};
                if(cpu.checkpoint(live,&scope->permit) || live.current_cycles!=origin.current_cycles+completed)
                    throw std::runtime_error("retained fixture counter mismatch");
                if(live.flags&LQ_CPU_CHECKPOINT_MMIO_BLOCKED)break;
                if(next.result.stop!=LQ_STOP_EXIT && next.result.stop!=LQ_STOP_BUDGET)break;
            }
            const auto frontier=scheduler.speculationFrontier(token,UINT64_MAX);
            if(completed>1 && !poll.cancelled() && !frontier.invalidated() &&
               (run.result.stop==LQ_STOP_EXIT || run.result.stop==LQ_STOP_BUDGET || run.result.stop==LQ_STOP_SLEEP)){
                status=cpu.retainedResult(LQ_RETAIN_SEAL,scope->opened.token,0,capsule,&scope->permit);
                if(!status){scope->opened.token=0;++sealed;run.result.cycles=completed;run.result.instructions=instructions;}
                else {++refused;completed=0;}
            }else completed=0;
            scheduler.rollbackSpeculation(token);retired=true;
        }catch(...){if(!retired)scheduler.rollbackSpeculation(token);throw;}
        return completed;
    }
    bool resolve(CheckedCpuSession& cpu,uint64_t acceptedOwnPs,uint64_t budget,LqCpuCheckedRun& out){
        if(!capsule.token)return false;
        // This closed-fixture pilot fails instead of pretending it can recover
        // a prefix after an unexpected earlier input has already been applied.
        if(budget!=run.result.cycles)throw std::runtime_error("retained fixture unexpected earlier frontier");
        LqRetainedReceipt receipt{};
        const int rc=cpu.retainedResult(LQ_RETAIN_APPLY,capsule.token,acceptedOwnPs,receipt);
        if(rc)throw std::runtime_error("retained fixture input changed or time refused: "+std::to_string(rc));
        if(receipt.raw_work!=capsule.raw_work)throw std::runtime_error("retained fixture repeated guest execution");
        capsule={};++applied;out=run;return true;
    }
};
}
