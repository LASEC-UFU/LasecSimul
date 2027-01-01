// Closed-owner architecture experiment using the actual timer/RCC adapter.
// No asynchronous producer/observer lease or product promotion is implied.
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "mcu/CheckedFirmwareLoader.hpp"
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "mcu/lqemu/CheckedStm32TimerAdapter.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "lqemu/time.h"
#include <windows.h>
#include <nlohmann/json.hpp>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace lasecsimul;
using namespace lasecsimul::mcu;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("Owner domain "+std::to_string(__LINE__)+": " #x);}while(0)
static std::string hex(std::span<const uint8_t> bytes){
    static const char* digits="0123456789abcdef";std::string out;out.reserve(bytes.size()*2);
    for(auto b:bytes){out+=digits[b>>4];out+=digits[b&15];}return out;
}
class Domain {
    CheckedFirmware m_image;
    std::unique_ptr<IMcuAdapter> m_adapter;
    std::vector<std::unique_ptr<QemuModule>> m_modules;
    CheckedClockSource* m_clocks=nullptr;CheckedIrqSource* m_irqs=nullptr;
    std::unique_ptr<CheckedCpuSession> m_cpu;
    uint8_t* m_ram=nullptr;size_t m_ramSize=0;
    LqClock m_clock{};uint64_t m_cycles=0,m_modelNow=0;
    bool m_sleeping=false,m_trace=false;uint64_t m_quantum;
    bool m_cacheDeadlines=true;
    bool m_invalidateWrites=true;
    mutable bool m_deadlineDirty=true;
    mutable uint64_t m_nextDue=UINT64_MAX;
    mutable std::vector<uint64_t> m_deadlines;
    uint64_t now() const {LqTime edge=0;CHECK(lq_clock_edge(&m_clock,0,&edge) && edge>=0);return uint64_t(edge)/1000+(edge%1000!=0);}
    uint64_t edge(uint64_t cycles) const {CHECK(cycles<=UINT64_MAX/62500);return (cycles*62500+999)/1000;}
    QemuModule& module(uint32_t address){
        for(auto& item:m_modules)if(address>=item->memStart() && address<=item->memEnd())return *item;
        throw std::runtime_error("unowned domain MMIO "+std::to_string(address));
    }
    uint64_t next(uint64_t at) const {
        ++deadlineQueries;
        if(!m_cacheDeadlines || m_deadlineDirty){
            ++deadlineScans;m_nextDue=UINT64_MAX;
            for(size_t i=0;i<m_modules.size();++i){const auto delay=m_modules[i]->nextWakeupDelayNs(at);uint64_t due=UINT64_MAX;
                if(delay!=QemuModule::kNoWakeup){CHECK(delay<=UINT64_MAX-at);due=at+delay;}
                m_deadlines[i]=due;m_nextDue=std::min(m_nextDue,due);
            }m_deadlineDirty=false;
        }
        CHECK(m_nextDue>=at);return m_nextDue;
    }
    void publish(uint64_t at){
        if(auto request=m_clocks->prepareClock(at)){
            m_deadlineDirty=true;
            bool success=false;
            if(!request->nativeChange)success=true;
            else {LqCpuClockState answer{};success=m_cpu->setFrequency(request->hz,answer)==0;}
            m_clocks->finishClock(request->token,success);CHECK(success);
            // This first proof keeps the configured nominal CPU frequency.
            CHECK(request->hz==16000000);
        }
        for(const auto& irq:m_irqs->sampleCheckedIrqs(at)){
            CHECK(!m_cpu->setIrq(irq.line,irq.level));++irqChanges;
            if(irq.level)m_sleeping=false;
        }
    }
    void events(uint64_t until){
        CHECK(until>=m_modelNow);
        for(unsigned guard=0;;){
            const auto due=next(m_modelNow);if(due>until)break;CHECK(++guard<1000000);
            for(size_t i=0;i<m_modules.size();++i)if(m_deadlines[i]==due)m_modules[i]->onWakeup(due);
            m_modelNow=due;m_deadlineDirty=true;publish(due);++peripheralEvents;
            CHECK(next(due)>due);
        }
        m_modelNow=until;
    }
    uint32_t read(uint32_t a,unsigned size,uint64_t cycle,LqMmioResult& out){
        CHECK(size==4);const auto at=edge(cycle+1);CHECK(next(m_modelNow)>at);
        auto& item=module(a);auto* timed=dynamic_cast<CheckedTimedModule*>(&item);
        const uint32_t value=uint32_t(timed?timed->readCheckedAt(a,at):item.readRegister(a));
        m_modelNow=at;m_deadlineDirty=true;out.exit=true;++mmio;
        if(m_trace)std::fprintf(stderr,"irqMmio=R,%llu,%u,%u,%u\n",(unsigned long long)at,a,size,value);
        return value;
    }
    void write(uint32_t a,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult& out){
        CHECK(size==4);const auto at=edge(cycle+1);CHECK(next(m_modelNow)>at);
        module(a).writeRegisterAt(a,value,at);m_modelNow=at;if(m_invalidateWrites)m_deadlineDirty=true;out.exit=true;++mmio;
        if(m_trace)std::fprintf(stderr,"irqMmio=W,%llu,%u,%u,%u\n",(unsigned long long)at,a,size,value);
    }
public:
    uint64_t runs=0,idles=0,peripheralEvents=0,irqChanges=0,mmio=0,instructions=0;
    mutable uint64_t deadlineScans=0,deadlineQueries=0;
    Domain(CheckedFirmware image,uint64_t quantum,bool trace):m_image(std::move(image)),m_quantum(quantum),m_trace(trace){
        CHECK(quantum && quantum<=1048576);m_adapter=makeCheckedStm32TimerAdapter(m_image.descriptor);
        m_modules=m_adapter->createModules();m_clocks=dynamic_cast<CheckedClockSource*>(m_adapter.get());m_irqs=dynamic_cast<CheckedIrqSource*>(m_adapter.get());CHECK(m_clocks && m_irqs);
        m_deadlines.resize(m_modules.size(),UINT64_MAX);m_cacheDeadlines=std::getenv("LQEMU_TEST_DOMAIN_NO_DEADLINE_CACHE")==nullptr;
        m_invalidateWrites=std::getenv("LQEMU_TEST_DOMAIN_SKIP_WRITE_INVALIDATION")==nullptr;
        for(auto& item:m_modules)item->reset();m_clocks->startClock(0);
        m_cpu=std::make_unique<CheckedCpuSession>(m_image.library,m_image.model,m_image.descriptor,
            CheckedCpuSession::Callbacks{[this](auto a,auto s,auto cycle,auto& out){return read(a,s,cycle,out);},
                [this](auto a,auto v,auto s,auto cycle,auto& out){write(a,v,s,cycle,out);}});
        CHECK(!m_cpu->start());
        for(const auto& map:m_image.memory){
            CHECK(!map.managed);if(map.bytes){CHECK(!m_cpu->map(map.base,map.bytes,map.access));if(map.base==0x20000000){m_ram=map.bytes->data();m_ramSize=map.bytes->size();}}
            else {CHECK(!m_cpu->mapStorage(map.base,map.size,map.host,map.owner,map.access));if(map.base==0x20000000){m_ram=static_cast<uint8_t*>(map.host);m_ramSize=map.size;}}
        }
        for(const auto& range:m_adapter->memoryRegions())CHECK(!m_cpu->mapMmio(uint32_t(range.start),uint32_t(range.end-range.start+1),3));
        CHECK(m_ram && !m_cpu->reset(LQ_RESET_POWER));LqCpuClockState initial{};CHECK(!m_cpu->clock(initial) && initial.frequency_hz==16000000);
        m_clock={initial.now_ps,initial.denominator,initial.phase,initial.period_num};CHECK(!m_clock.now_ps && !m_clock.phase);
        publish(0);
    }
    ~Domain(){if(m_cpu && !m_cpu->closed())try{close();}catch(...){}}
    void advance(uint64_t end){
        CHECK(end<=uint64_t(INT64_MAX)/1000);
        unsigned zero=0;
        for(;;){
            auto due=next(m_modelNow);if(m_sleeping && due>=end)break;
            if(m_sleeping){
                // The IRQ at an exact CPU edge precedes that edge's execution.
                CHECK(due!=UINT64_MAX && due>=now());const auto available=lq_clock_budget(&m_clock,LqTime(due*1000));
                const auto budget=available?available-uint64_t(edge(m_cycles+available)==due):0;
                if(budget){LqCpuIdleResult idle{};CHECK(!m_cpu->idle(budget,idle) && idle.cycles<=budget);++idles;
                    CHECK(lq_clock_advance(&m_clock,idle.cycles));m_cycles+=idle.cycles;if(idle.wakeup)m_sleeping=false;}
                events(due);if(!m_sleeping)continue;
                LqCpuIdleState idle{};CHECK(!m_cpu->queryIdle(idle));m_sleeping=idle.sleeping;if(m_sleeping)continue;
            }
            due=next(m_modelNow);const auto boundary=std::min(end,due);CHECK(boundary);
            auto budget=std::min(m_quantum,lq_clock_budget_before(&m_clock,LqTime(boundary*1000)));
            if(!budget){if(boundary==end)break;events(boundary);budget=std::min(m_quantum,lq_clock_budget_before(&m_clock,LqTime(end*1000)));CHECK(budget);}
            LqCpuCheckedRun run{};const int rc=m_cpu->run(budget,run);++runs;
            if(auto error=m_cpu->takeCallbackFailure())std::rethrow_exception(error);
            CHECK(!rc && run.has_stop && !run.time_status && run.result.cycles<=budget);
            CHECK(lq_clock_advance(&m_clock,run.result.cycles));m_cycles+=run.result.cycles;instructions+=run.result.instructions;
            CHECK(run.result.stop==LQ_STOP_EXIT || run.result.stop==LQ_STOP_BUDGET || run.result.stop==LQ_STOP_SLEEP);
            m_sleeping=run.result.stop==LQ_STOP_SLEEP;
            if(run.result.cycles)zero=0;else CHECK(++zero<64);
            publish(now());
        }
    }
    uint32_t word(unsigned index) const {uint32_t value=0;std::memcpy(&value,m_ram+4*index,4);return value;}
    nlohmann::json snapshot(){
        std::array<uint64_t,17> regs{};for(unsigned i=0;i<17;++i){unsigned bits=0;CHECK(!m_cpu->getReg(i==16?25:i,regs[i],bits) && bits==32);}
        LqCpuClockState clock{};uint64_t cycles=0;CHECK(!m_cpu->clock(clock) && !m_cpu->cycles(cycles) && cycles==m_cycles);
        CHECK(clock.now_ps==m_clock.now_ps && clock.phase==m_clock.phase);
        size_t needed=0;int rc=m_cpu->save(nullptr,0,needed);CHECK((!rc || rc==-ENOSPC) && needed>288);
        std::vector<uint8_t> blob(needed);CHECK(!m_cpu->save(blob.data(),blob.size(),needed));
        return {{"fullSnapshotAvailable",true},{"fullSnapshotHex",hex(blob)},{"regs",regs},{"logicalCycles",cycles},
            {"clock",{{"nowPs",clock.now_ps},{"periodNum",clock.period_num},{"denominator",clock.denominator},{"phase",clock.phase},{"frequencyHz",clock.frequency_hz}}}};
    }
    std::string ram() const {return hex({m_ram,m_ramSize});}
    size_t ramSize() const {return m_ramSize;}
    bool deadlineCacheEnabled() const {return m_cacheDeadlines;}
    void close(){m_clocks->stopClock();for(unsigned retry=0;;++retry){const int rc=m_cpu->close();if(!rc)break;CHECK((rc==-EAGAIN || rc==-EBUSY) && retry<1000);Sleep(1);}CHECK(m_cpu->closed());}
};
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==9 || argc==10);const auto warm=std::stoull(argv[4])*1000000,end=warm+std::stoull(argv[5])*1000000;
    const auto quantum=std::stoull(argv[6]);const auto owner=std::stoul(argv[7]);const bool trace=std::stoul(argv[8])!=0,snapshot=argc==10;
    CHECK(warm && end>warm && owner<sizeof(DWORD_PTR)*8);
    const DWORD_PTR old=SetThreadAffinityMask(GetCurrentThread(),DWORD_PTR(1)<<owner);CHECK(old);
    struct Restore {DWORD_PTR mask;~Restore(){SetThreadAffinityMask(GetCurrentThread(),mask);}} restore{old};
    CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];Domain domain(loadCheckedFirmwareFile(file),quantum,trace);
    domain.advance(warm);const auto before=domain.word(0);CHECK(before==warm/10000-1 && domain.word(1)==44);
    auto warmCpu=snapshot?domain.snapshot():nlohmann::json{};auto warmRam=snapshot?domain.ram():std::string{};
    const auto beforeRuns=domain.runs,beforeIdles=domain.idles;const auto start=std::chrono::steady_clock::now();domain.advance(end);
    const double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();CHECK(domain.word(0)-before==(end-warm)/10000 && domain.word(1)==44);
    if(snapshot){std::ofstream out(std::filesystem::path(argv[9]),std::ios::binary);CHECK(out);out<<nlohmann::json{{"ramBase",0x20000000},{"ramBytes",domain.ramSize()},
        {"warmupNs",warm},{"endNs",end},{"warmRamHex",warmRam},{"endRamHex",domain.ram()},{"warmCpu",warmCpu},{"endCpu",domain.snapshot()}}.dump()<<'\n';CHECK(out);}
    const auto runs=domain.runs-beforeRuns,idles=domain.idles-beforeIdles;domain.close();CHECK(SetThreadAffinityMask(GetCurrentThread(),old));restore.mask=old;
    std::cout<<"ownerDomain="<<nlohmann::json{{"passed",true},{"quantum",quantum},{"achievedFactor",double(end-warm)/1e9/elapsed},{"wallSeconds",elapsed},
        {"measuredVirtualNs",end-warm},{"warmupNs",warm},{"interrupts",(end-warm)/10000},{"runs",runs},{"idles",idles},{"mmioLifetime",domain.mmio},
        {"peripheralEventsLifetime",domain.peripheralEvents},{"irqChangesLifetime",domain.irqChanges},{"instructionsLifetime",domain.instructions},
        {"deadlineScansLifetime",domain.deadlineScans},{"deadlineQueriesLifetime",domain.deadlineQueries},{"deadlineCacheEnabled",domain.deadlineCacheEnabled()},
        {"affinityRestored",true},{"shutdownCompleted",true},{"closedWorldExperiment",true},{"productSchedulerIntegrated",false}}.dump()<<'\n';return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
