// Private one-MCU closed fixture: configure only AFTER managed bindings exist.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "live_frontier.hpp"
#include "live_ingress.h"
#include <cstdlib>
namespace managed_live_frontier {
using native_frontier_probe::Scheduler;
using native_frontier_probe::CheckedCpuSession;
class Deferred {
    using Mapping=lasecsimul::mcu::CheckedFirmware::Mapping;
    Scheduler& m_scheduler;
    std::vector<Mapping> m_maps;
    std::shared_ptr<live_frontier::State> m_state;
    bool m_injected=false;
    unsigned m_injectionMode=0;
public:
    explicit Deferred(Scheduler& scheduler):m_scheduler(scheduler){
        if(const char* value=std::getenv("LQEMU_TEST_MANAGED_LATE_INPUT"))
            m_injectionMode=std::string_view(value)=="zero"?1:2;
    }
    void configure(std::vector<Mapping> maps){
        if(m_state)throw std::logic_error("managed live fixture already configured");
        m_maps=std::move(maps);m_state=std::make_shared<live_frontier::State>(m_maps);
    }
    int map(CheckedCpuSession& cpu,const Mapping& original){
        for(const auto& map:m_maps)if(map.base==original.base)return m_state->map(cpu,map);
        return -EINVAL;
    }
    int bind(CheckedCpuSession& cpu,uint64_t now){
        int rc=m_state->bind(cpu,now);if(rc)return rc;
        const auto origin=m_state->originPs();auto* scheduler=&m_scheduler;
        cpu.liveInputClock([scheduler,origin]{const auto now=scheduler->nowNs();
            if(now>uint64_t(INT64_MAX)/1000 || now*1000<origin)throw std::overflow_error("managed input clock invalid");return now*1000-origin;});
        return 0;
    }
    uint64_t plan(Scheduler& scheduler,CheckedCpuSession& cpu,uint64_t maximum){
        m_state->revision(cpu.liveRevision());const auto units=m_state->plan(scheduler,cpu,maximum);
        if(!m_injected && m_injectionMode && units>2){
            const uint64_t at=scheduler.nowNs()+(m_injectionMode==1?1:100);
            // Deliberately registered AFTER the future was opened. The event
            // must recover before this callback can query or admit any input.
            scheduler.scheduleAt(at,[this,&cpu,at]{
                uint64_t cycles=0;if(cpu.cycles(cycles))throw std::runtime_error("managed late observer saw private CPU");
                for(const auto& map:m_maps)if(map.access&2){syncAccepted(cpu,map.base,4,at);break;}
                if(cpu.setIrq(0,false))throw std::runtime_error("managed late IRQ refused");
                std::fprintf(stderr,"managedLateInput={\"atNs\":%llu,\"cycles\":%llu,\"revision\":%llu}\n",
                    (unsigned long long)at,(unsigned long long)cycles,(unsigned long long)cpu.liveRevision());
            });m_injected=true;
        }
        return units;
    }
    bool accept(CheckedCpuSession& cpu,uint64_t at,uint64_t budget,LqCpuCheckedRun& out){m_state->revision(cpu.liveRevision());return m_state->accept(cpu,at,budget,out);}
    int normal(CheckedCpuSession& cpu,uint64_t at,uint64_t budget,LqCpuCheckedRun& out){m_state->revision(cpu.liveRevision());return m_state->normal(cpu,at,budget,out);}
    void discard(CheckedCpuSession& cpu){if(m_state){m_state->revision(cpu.liveRevision());m_state->discard(cpu);}}
    bool pending() const {return m_state && m_state->pending();}
    bool recover(CheckedCpuSession& cpu,int64_t cutoff,uint64_t at,LqLiveReceipt& out){return m_state && m_state->recover(cpu,cutoff,at,out);}
    void syncAccepted(CheckedCpuSession& cpu,uint32_t address,size_t size,uint64_t at){
        if(!m_state)throw std::logic_error("unconfigured managed live fixture");
        const uint64_t origin=m_state->originPs();
        if(at>uint64_t(INT64_MAX)/1000 || at*1000<origin)throw std::overflow_error("managed DMA clock invalid");
        m_state->syncAccepted(cpu,address,size,at*1000-origin);
    }
};
}
