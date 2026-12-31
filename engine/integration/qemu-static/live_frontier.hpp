// Closed static IRQ fixture only. A general participant lease is still needed.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "native_frontier_probe.hpp"
#include "live_block.h"
#include "mcu/CheckedFirmware.hpp"
#include <algorithm>
#include <cstring>
#include <unordered_set>
namespace live_frontier {
using native_frontier_probe::CheckedCpuSession;
using native_frontier_probe::Scheduler;
class State {
    using Mapping=lasecsimul::mcu::CheckedFirmware::Mapping;
    struct Span {uintptr_t host;size_t size;std::shared_ptr<std::vector<uint8_t>> bytes;};
    std::vector<Mapping> m_maps;
    std::vector<Span> m_spans;
    std::vector<LqLiveBinding> m_bindings;
    LqLiveReceipt m_future{};
    uint64_t m_revision=1,m_originPs=0;
    uint64_t m_calls=0,m_opened=0,m_accepted=0,m_aborted=0,m_units=0,m_normal=0;
    static uintptr_t host(const Mapping& map){return reinterpret_cast<uintptr_t>(map.bytes?map.bytes->data():map.host);}
    static size_t size(const Mapping& map){return map.bytes?map.bytes->size():map.size;}
public:
    bool pending() const {return m_future.token!=0;}
    void revision(uint64_t value){m_revision=value;}
    uint64_t originPs() const {return m_originPs;}
    template<class Cpu> bool recover(Cpu& cpu,int64_t cutoff,uint64_t accepted,LqLiveReceipt& out){
        if(!m_future.token)return false;
        m_revision=cpu.liveRevision();const auto raw=m_future.raw_work;
        const int rc=cpu.liveRecover(m_future.token,cutoff,accepted,m_revision,out);
        if(rc)throw std::runtime_error("live runtime recovery refused: "+std::to_string(rc));
        m_future=out; // retain any replacement token on a post-rollback failure
        if(out.prepare_status || out.run_status<0 || out.token || out.raw_work<raw)
            throw std::runtime_error("live runtime recovery incomplete");
        m_future={};++m_aborted;return true;
    }
    template<class Cpu> void syncAccepted(Cpu& cpu,uint32_t address,size_t length,uint64_t accepted){
        if(m_future.token)throw std::logic_error("accepted write before private recovery");
        for(const auto& map:m_maps){const auto first=host(map),bytes=size(map);
            if(!(map.access&2) || address<map.base || length>bytes || address-map.base>bytes-length)continue;
            for(size_t offset=0;offset<length;){const auto count=uint32_t(std::min<size_t>(65536,length-offset));LqLiveReceipt out{};
                m_revision=cpu.liveRevision();int rc=cpu.liveWrite(address+uint32_t(offset),reinterpret_cast<const void*>(first+address-map.base+offset),count,accepted,m_revision,out);
                if(rc)throw std::runtime_error("accepted DMA synchronization refused: "+std::to_string(rc));
                m_revision=out.revision;offset+=count;
            }return;
        }throw std::runtime_error("accepted DMA synchronization has no writable mapping");
    }
    explicit State(const std::vector<Mapping>& maps):m_maps(maps){
        for(const auto& map:maps){
            const auto length=size(map);const auto start=host(map);
            if(map.managed || !start || !length || length>UINT32_MAX || start>UINTPTR_MAX-length ||
               (map.bytes && (map.owner || map.host || map.size)) || (!map.bytes && !map.owner))
                throw std::runtime_error("live fixture requires complete owner-held raw mappings");
            m_spans.push_back({start,length,{}});
            m_bindings.push_back({map.base,uint32_t(length),map.access,0,reinterpret_cast<void*>(start)});
        }
        std::sort(m_spans.begin(),m_spans.end(),[](const Span& a,const Span& b){return a.host<b.host;});
        std::vector<Span> merged;
        for(const auto& span:m_spans){
            if(!merged.empty() && span.host-merged.back().host<merged.back().size)
                merged.back().size=std::max(merged.back().size,span.host-merged.back().host+span.size);
            else merged.push_back(span);
        }
        m_spans=std::move(merged);size_t total=0;
        for(auto& span:m_spans){if(span.size>16*1024*1024-total)throw std::runtime_error("live fixture memory limit");total+=span.size;
            span.bytes=std::make_shared<std::vector<uint8_t>>(reinterpret_cast<const uint8_t*>(span.host),reinterpret_cast<const uint8_t*>(span.host+span.size));}
    }
    ~State(){std::fprintf(stderr,"liveFrontier={\"calls\":%llu,\"opened\":%llu,\"accepted\":%llu,\"aborted\":%llu,\"units\":%llu,\"normal\":%llu}\n",
        (unsigned long long)m_calls,(unsigned long long)m_opened,(unsigned long long)m_accepted,(unsigned long long)m_aborted,(unsigned long long)m_units,(unsigned long long)m_normal);}
    int map(CheckedCpuSession& cpu,const Mapping& map){
        const auto start=host(map);const auto length=size(map);
        for(const auto& span:m_spans)if(start>=span.host && start-span.host<=span.size && length<=span.size-(start-span.host))
            return cpu.mapStorage(map.base,uint32_t(length),span.bytes->data()+(start-span.host),span.bytes,map.access);
        return -EINVAL;
    }
    int bind(CheckedCpuSession& cpu,uint64_t nowNs){
        LqCpuCheckedRun ready{};if(int rc=cpu.run(0,ready))return rc;
        if(!ready.has_stop || ready.time_status || ready.result.cycles || ready.result.instructions)return -EPROTO;
        LqCpuClockState clock{};if(int rc=cpu.clock(clock))return rc;
        if(nowNs>uint64_t(INT64_MAX)/1000 || clock.now_ps<0 || uint64_t(clock.now_ps)>nowNs*1000 || clock.phase)return -EINVAL;
        m_originPs=nowNs*1000-uint64_t(clock.now_ps);return cpu.liveBind(m_bindings,m_revision);
    }
    void discard(CheckedCpuSession& cpu){
        if(!m_future.token)return;
        LqLiveReceipt out{};if(cpu.liveResolve(m_future.token,false,0,m_revision,out))throw std::runtime_error("live fixture abort failed");
        m_future={};++m_aborted;
    }
    uint64_t plan(Scheduler& scheduler,CheckedCpuSession& cpu,uint64_t maximum){
        if(maximum<=1)return 0;
        if(m_future.token)throw std::logic_error("live fixture double future");
        ++m_calls;const uint64_t now=scheduler.nowNs();
        if(now>uint64_t(INT64_MAX)/1000 || now*1000<m_originPs)throw std::overflow_error("live fixture origin overflow");
        int rc=cpu.liveExecute(true,maximum,now*1000-m_originPs,m_revision,m_future);
        if(rc==-ENOTSUP || rc==-EBUSY){m_future={};return 0;}
        if(rc)throw std::runtime_error("live fixture execute failed: "+std::to_string(rc));
        ++m_opened;const auto units=m_future.end_cycles-m_future.start_cycles;
        if(m_future.stage!=LQ_LIVE_ACTIVE || !m_future.token || units>maximum)throw std::runtime_error("live fixture receipt invalid");
        const uint64_t own=uint64_t(m_future.own.now_ps)+(m_future.own.phase!=0);
        if(own>uint64_t(INT64_MAX)-m_originPs-999)throw std::overflow_error("live fixture future overflow");
        const uint64_t edge=(m_originPs+own+999)/1000;
        if(m_future.run_status<0 || m_future.prepare_status || !m_future.run.has_stop || m_future.run.time_status || units<=1 ||
           (m_future.run.result.stop!=LQ_STOP_EXIT && m_future.run.result.stop!=LQ_STOP_BUDGET && m_future.run.result.stop!=LQ_STOP_SLEEP) ||
           scheduler.nowNs()!=now || scheduler.cpuBoundaryPending() || scheduler.nextEventSnapshotNs()<=edge){discard(cpu);return 0;}
        m_units+=units;return units;
    }
    bool accept(CheckedCpuSession& cpu,uint64_t acceptedOwnPs,uint64_t budget,LqCpuCheckedRun& out){
        if(!m_future.token)return false;
        if(budget!=m_future.run.result.cycles)throw std::runtime_error("live fixture unexpected earlier input");
        LqLiveReceipt result{};const int rc=cpu.liveResolve(m_future.token,true,acceptedOwnPs,m_revision,result);
        if(rc)throw std::runtime_error("live fixture accept refused: "+std::to_string(rc)+
            " accepted="+std::to_string(acceptedOwnPs)+" future="+std::to_string(m_future.own.now_ps)+
            " phase="+std::to_string(m_future.own.phase)+" origin="+std::to_string(m_future.origin.now_ps)+
            " start="+std::to_string(m_future.start_cycles)+" end="+std::to_string(m_future.end_cycles));
        if(result.raw_work!=m_future.raw_work)throw std::runtime_error("live fixture replayed guest work");
        out=m_future.run;m_future={};++m_accepted;return true;
    }
    int normal(CheckedCpuSession& cpu,uint64_t acceptedOwnPs,uint64_t budget,LqCpuCheckedRun& out){
        LqLiveReceipt result{};int rc=cpu.liveExecute(false,budget,acceptedOwnPs,m_revision,result);if(rc)return rc;
        if(result.stage!=LQ_LIVE_STEP || result.token || result.prepare_status)throw std::runtime_error("live fixture normal receipt invalid");
        ++m_normal;out=result.run;return result.run_status;
    }
};
}
