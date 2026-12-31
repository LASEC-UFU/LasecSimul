// Private closed-fixture forecast through the real TCG, restored before return.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "CheckedCpuSession.hpp"
#include "simulation/Scheduler.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <functional>
#include <memory>
#include <stdexcept>
#include <vector>
#ifndef LQ_NATIVE_PROBE_CORRUPT_COUNT
#define LQ_NATIVE_PROBE_CORRUPT_COUNT 0
#endif
namespace native_frontier_probe {
using lasecsimul::mcu::lqemu::CheckedCpuSession;
using lasecsimul::simulation::Scheduler;
inline CheckedCpuSession* observedCpu=nullptr; // private single-MCU fixture only
struct Stats {
    uint64_t calls=0,opened=0,refused=0,restored=0,units=0,blocked=0,cancelled=0,zero=0,verified=0;
    int lastRefusal=0;
    ~Stats(){std::fprintf(stderr,"nativeFrontierProbe={\"calls\":%llu,\"opened\":%llu,\"refused\":%llu,\"restored\":%llu,\"units\":%llu,\"blocked\":%llu,\"cancelled\":%llu,\"zero\":%llu,\"verified\":%llu,\"lastRefusal\":%d}\n",
        (unsigned long long)calls,(unsigned long long)opened,(unsigned long long)refused,(unsigned long long)restored,
        (unsigned long long)units,(unsigned long long)blocked,(unsigned long long)cancelled,(unsigned long long)zero,(unsigned long long)verified,lastRefusal);}
};
// Caller proves this fixture has no unregistered raw-memory writer/observer.
// The fence protects synchronous discovery only. The returned count is NOT
// a lease through a future completion, nor authority for a production grant.
inline uint64_t count(Scheduler& scheduler,CheckedCpuSession& cpu,uint64_t maximum,Stats& stats,
    const std::function<std::vector<uint8_t>()>& memoryCopy={})
{
    if(maximum<=1 || !cpu.supportsCheckpoint())return 0;
    ++stats.calls;
    struct Scope {
        CheckedCpuSession* cpu=nullptr;
        LqCpuCheckpointState opened{};
        lasecsimul::simulation::AcceptedAccessPermit permit;
        bool restored=false;
    };
    auto scope=std::make_shared<Scope>();scope->cpu=&cpu;
    auto registers=[&]{std::array<uint64_t,17> values{};
        for(unsigned i=0;i<17;++i){unsigned bits=0;if(cpu.getReg(i==16?25:i,values[i],bits) || bits!=32)
            throw std::runtime_error("native frontier register query failed");}return values;};
    std::array<uint64_t,17> beforeRegisters{};LqCpuClockState beforeClock{};uint64_t beforeCycles=0;std::vector<uint8_t> beforeMemory;
    if(memoryCopy){beforeRegisters=registers();beforeMemory=memoryCopy();
        if(cpu.clock(beforeClock) || cpu.cycles(beforeCycles))throw std::runtime_error("native frontier initial clock query failed");}
    const auto now=scheduler.nowNs();
    const auto token=scheduler.guardSpeculation([scope]{
        if(!scope->opened.token)return;
        LqCpuCheckpointResolution abort{sizeof(abort),0,scope->opened.generation,scope->opened.token,0};
        LqCpuCheckpointState state{};
        const int rc=scope->cpu->resolveCheckpoint(abort,state,&scope->permit);
        if(rc)throw std::runtime_error("native frontier rollback failed: "+std::to_string(rc));
        scope->opened.token=0;scope->restored=true;
    });
    uint64_t completed=0;bool retired=false;
    try {
        auto poll=scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);
        scope->permit=scheduler.speculationAccessPermit(token);
        LqCpuCheckpointState origin{};const int query=cpu.checkpoint(origin,&scope->permit);
        if(query)throw std::runtime_error("native frontier checkpoint query failed: "+std::to_string(query));
        LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,origin.generation,16*1024*1024,0,0};
        const int opened=cpu.beginCheckpoint(config,scope->opened,&scope->permit);
        if(opened){++stats.refused;stats.lastRefusal=opened;}
        else {
            ++stats.opened;maximum=std::min(maximum,scope->opened.maximum_cycles);
            unsigned zero=0;
            while(completed<maximum && !poll.cancelled()){
                const auto grant=std::min<uint64_t>(64,maximum-completed);LqCpuCheckedRun result{};
                const int status=cpu.run(grant,result,&scope->permit);
                if(status || !result.has_stop || result.time_status || result.result.cycles>grant || result.result.instructions>result.result.cycles)
                    throw std::runtime_error("native frontier run receipt invalid");
                completed+=result.result.cycles;
                if(result.result.stop!=LQ_STOP_EXIT && result.result.stop!=LQ_STOP_BUDGET)break;
                if(result.result.cycles==0 && ++zero>16)break;
                LqCpuCheckpointState live{};
                if(cpu.checkpoint(live,&scope->permit))throw std::runtime_error("native frontier live query failed");
                if(live.current_cycles!=origin.current_cycles+completed)throw std::runtime_error("native frontier counter mismatch");
                if(live.flags&LQ_CPU_CHECKPOINT_MMIO_BLOCKED){++stats.blocked;break;}
            }
            stats.units+=completed;
            if(!completed)++stats.zero;
        }
        const auto frontier=scheduler.speculationFrontier(token,UINT64_MAX);
        if(poll.cancelled() || frontier.invalidated() || scheduler.nowNs()!=now){++stats.cancelled;completed=0;}
        scheduler.rollbackSpeculation(token);retired=true;
    }catch(...){if(!retired)scheduler.rollbackSpeculation(token);throw;}
    if(scope->restored)++stats.restored;
    if(memoryCopy){LqCpuClockState after{};uint64_t cycles=0;
        if(registers()!=beforeRegisters || memoryCopy()!=beforeMemory || cpu.clock(after) || cpu.cycles(cycles) || cycles!=beforeCycles ||
           after.now_ps!=beforeClock.now_ps || after.period_num!=beforeClock.period_num || after.denominator!=beforeClock.denominator ||
           after.phase!=beforeClock.phase || after.frequency_hz!=beforeClock.frequency_hz || scheduler.nowNs()!=now)
            throw std::runtime_error("native frontier rollback state differs");
        ++stats.verified;
    }
    return completed+(LQ_NATIVE_PROBE_CORRUPT_COUNT && completed>1?2:0);
}
}
