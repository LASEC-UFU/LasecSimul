// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32TimerAdapter.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "lqemu/chip.h"
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>
#include <tuple>
using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
struct Trace {
    struct Write {uint32_t timer,offset,value;uint64_t at;};
    struct Rcc {uint64_t at,hz,cfgr,gate,reset;};
    struct Edge {uint32_t timer;uint64_t at;};
    std::vector<Write> writes;std::vector<Rcc> clocks;std::vector<Edge> wakes,early;
    std::vector<std::tuple<uint32_t,uint64_t,bool>> irqs;
};
class TimerProbe final:public QemuModule,public CheckedTimedModule {
    std::unique_ptr<QemuModule> m_inner;CheckedTimedModule* m_timed;Trace& m_trace;
public:
    TimerProbe(std::unique_ptr<QemuModule> inner,Trace& trace):QemuModule(inner->kind(),inner->index(),inner->memStart(),inner->memEnd()),m_inner(std::move(inner)),m_timed(dynamic_cast<CheckedTimedModule*>(m_inner.get())),m_trace(trace){CHECK(m_timed);}
    void reset() override {m_inner->reset();}
    uint64_t readRegister(uint64_t a) override {return m_inner->readRegister(a);}
    uint64_t readCheckedAt(uint64_t a,uint64_t at) override {return m_timed->readCheckedAt(a,at);}
    void writeRegister(uint64_t a,uint64_t v) override {m_inner->writeRegister(a,v);}
    void writeRegisterAt(uint64_t a,uint64_t v,uint64_t at) override {m_inner->writeRegisterAt(a,v,at);m_trace.writes.push_back({index(),static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(v),at});}
    uint64_t nextWakeupDelayNs(uint64_t at) const override {return m_inner->nextWakeupDelayNs(at);}
    void onWakeup(uint64_t at) override {m_inner->onWakeup(at);const bool update=(m_timed->readCheckedAt(memStart()+16,at)&1)!=0;(update?m_trace.wakes:m_trace.early).push_back({index(),at});}
};
class AdapterProbe final:public IMcuAdapter,public CheckedClockSource,public CheckedIrqSource {
    std::unique_ptr<IMcuAdapter> m_inner;CheckedClockSource* m_clock;CheckedIrqSource* m_irq;
    Trace& m_trace;mutable QemuModule* m_rcc=nullptr;mutable std::vector<QemuModule*> m_timers;
    std::optional<Request> m_request;uint64_t m_at=0,m_hz=16000000;
public:
    AdapterProbe(std::span<const uint8_t> descriptor,Trace& trace):m_inner(makeCheckedStm32TimerAdapter(descriptor)),m_clock(dynamic_cast<CheckedClockSource*>(m_inner.get())),m_irq(dynamic_cast<CheckedIrqSource*>(m_inner.get())),m_trace(trace){CHECK(m_clock && m_irq);}
    const char* chipId() const override {return m_inner->chipId();}
    QemuLaunchSpec buildLaunchArgs(std::string_view p) const override {return m_inner->buildLaunchArgs(p);}
    std::span<const MemoryRegion> memoryRegions() const override {return m_inner->memoryRegions();}
    std::span<const PinMapping> pinMap() const override {return m_inner->pinMap();}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {
        auto result=m_inner->createModules();for(auto& m:result){if(m->kind()==ModuleKind::Reset)m_rcc=m.get();
            if(m->kind()==ModuleKind::Timer){m=std::make_unique<TimerProbe>(std::move(m),m_trace);m_timers.push_back(m.get());}}
        return result;
    }
    bool requiresCheckedClock() const override {return true;}
    void startClock(uint64_t origin) override {m_clock->startClock(origin);m_trace.clocks.push_back({origin,16000000,0,0,0});}
    bool clockBoundaryPending() const override {return m_clock->clockBoundaryPending();}
    std::optional<Request> prepareClock(uint64_t at) override {m_at=at;m_request=m_clock->prepareClock(at);return m_request;}
    void finishClock(uint64_t token,bool success) override {
        m_clock->finishClock(token,success);
        if(success && m_request){m_hz=m_request->hz;const uint64_t base=m_rcc->memStart();Trace::Rcc now{m_at,m_hz,m_rcc->readRegister(base+8),m_rcc->readRegister(base+0x40),m_rcc->readRegister(base+0x20)};
            const auto& old=m_trace.clocks.back();if(now.hz!=old.hz || now.cfgr!=old.cfgr || now.gate!=old.gate || now.reset!=old.reset)m_trace.clocks.push_back(now);}
        m_request.reset();
    }
    void stopClock() override {m_clock->stopClock();}
    bool noWakeups(uint64_t at) const {for(auto* t:m_timers)if(t->nextWakeupDelayNs(at)!=UINT64_MAX)return false;return true;}
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t at) override {auto result=m_irq->sampleCheckedIrqs(at);for(const auto& irq:result)if(irq.line==28 || irq.line==29)m_trace.irqs.emplace_back(irq.line,at,irq.level);return result;}
};
static void cold(std::span<const uint8_t> descriptor){
    auto adapter=makeCheckedStm32TimerAdapter(descriptor);auto modules=adapter->createModules();CHECK(modules.size()==14 && adapter->memoryRegions().size()==14);
    auto* clock=dynamic_cast<CheckedClockSource*>(adapter.get());auto* rcc=modules[11].get();auto* timer=modules[12].get();auto* timed=dynamic_cast<CheckedTimedModule*>(timer);CHECK(clock && timed);
    auto rccWrite=[&](uint32_t offset,uint32_t v,uint64_t at,bool commit=true){rcc->writeRegisterAt(rcc->memStart()+offset,v,at);auto request=clock->prepareClock(at);CHECK(request);clock->finishClock(request->token,commit);};
    clock->startClock(0);rccWrite(0x40,3,0);timer->writeRegisterAt(timer->memStart()+40,15,0);timer->writeRegisterAt(timer->memStart()+44,99,0);
    timer->writeRegisterAt(timer->memStart()+20,1,0);timer->writeRegisterAt(timer->memStart()+16,0,0);timer->writeRegisterAt(timer->memStart()+12,1,0);timer->writeRegisterAt(timer->memStart(),1,0);
    CHECK(timed->readCheckedAt(timer->memStart()+36,50001)==50);
    rccWrite(8,5u<<10,50001);CHECK(timer->nextWakeupDelayNs(50001)==99998);
    rccWrite(8,(5u<<10)|0x80,50002,false);CHECK(timer->nextWakeupDelayNs(50002)==99997 && rcc->readRegister(rcc->memStart()+8)==(5u<<10));
    rccWrite(0x40,2,60000);CHECK(timed->readCheckedAt(timer->memStart()+36,70000)==0);
    rccWrite(0x40,3,80000);CHECK(timed->readCheckedAt(timer->memStart()+36,80000)==55 && timer->nextWakeupDelayNs(80000)==89999);
    rccWrite(0x20,1,81000);timer->writeRegisterAt(timer->memStart(),1,81001);CHECK(timed->readCheckedAt(timer->memStart(),81001)==0);
    rccWrite(0x20,0,82000);CHECK(timed->readCheckedAt(timer->memStart()+44,82000)==UINT32_MAX);
    auto* shortTimer=dynamic_cast<CheckedTimedModule*>(modules[13].get());CHECK(shortTimer && shortTimer->readCheckedAt(modules[13]->memStart()+44,82000)==65535);
    LqChipView view{};CHECK(lq_chip_open(&view,descriptor.data(),descriptor.size()));uint32_t owner=LQ_CHIP_NONE;const uint8_t* block=nullptr;
    for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){const auto* row=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);if(std::string_view(lq_chip_string(&view,lq_chip_word(row,0)))=="TIM2"){owner=i;block=row;}}
    CHECK(block);std::vector<std::pair<size_t,uint32_t>> invalid{{static_cast<size_t>(block-view.image)+12,0x40023800}};
    for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PARAMETER);++i){const auto* row=lq_chip_record(&view,LQ_CHIP_PARAMETER,i);
        if(lq_chip_word(row,0)==owner && std::string_view(lq_chip_string(&view,lq_chip_word(row,1)))=="counter-bits")invalid.emplace_back(static_cast<size_t>(row-view.image)+8,8);}
    for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_IRQ);++i){const auto* row=lq_chip_record(&view,LQ_CHIP_IRQ,i);if(lq_chip_word(row,0)==owner)invalid.emplace_back(static_cast<size_t>(row-view.image)+4,5);}
    CHECK(invalid.size()==3);
    for(const auto& [offset,value]:invalid){auto bytes=std::vector<uint8_t>(descriptor.begin(),descriptor.end());for(unsigned i=0;i<4;++i)bytes.at(offset+i)=static_cast<uint8_t>(value>>(8*i));
        bool rejected=false;try{makeCheckedStm32TimerAdapter(bytes);}catch(const std::runtime_error&){rejected=true;}CHECK(rejected);}
}
int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==6 || argc==7);const bool stop=argc==7;const uint64_t origin=std::stoull(argv[5]);
        const char* mode=std::getenv("LASECSIMUL_LQEMU_CLOCK");const bool unsupported=!mode || std::string(mode)!="rational";
        mcu::CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(options);cold(image.descriptor);
        Trace trace;auto adapter=std::make_unique<AdapterProbe>(image.descriptor,trace);auto* probe=adapter.get();
        uint8_t* ram=nullptr;std::weak_ptr<void> lease;for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);lease=m.owner;}CHECK(ram);
        auto word=[&](unsigned at){uint32_t v;std::memcpy(&v,ram+at,4);return v;};
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
        session.components().registerFactory("timers",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
        const auto chip=session.addComponent("timers",{});auto* component=session.mcuComponentForTesting(chip);
        session.scheduler().setRealTimeRate(std::stod(argv[4]));if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
        bool refused=false;try{session.loadCheckedMcuFirmware(chip,std::move(image));}catch(const std::runtime_error&){refused=true;}
        if(unsupported){CHECK(refused);session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked STM32 timers: startup=unsupported leases=retired\n";return 0;}
        CHECK(!refused);session.scheduler().scheduleAt(origin+(stop?3000:50000),[&]{session.scheduler().pause();});session.scheduler().resume();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
        auto paused=[&]{while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}};paused();
        if(stop){
            session.scheduler().submitOwnerTask([&]{CHECK(component->firmwareRunning() && trace.wakes.empty());component->stopFirmware();CHECK(lease.expired());}).get();
            session.scheduler().scheduleAt(origin+50000,[&]{session.scheduler().pause();});session.scheduler().resume();paused();
            session.scheduler().submitOwnerTask([&]{CHECK(trace.wakes.empty() && trace.irqs.empty() && probe->noWakeups(origin+50000));}).get();
            session.stopSimulation();std::cout<<"Checked STM32 timers: stopBeforeUpdate=1 staleCallbacks=inert leases=retired\n";return 0;
        }
        session.scheduler().submitOwnerTask([&]{
            if(!component->firmwareRunning())throw std::runtime_error(component->qemuLogs());
            CHECK(word(0)==3 && word(4)==3 && word(8)==44 && word(12)==45 && word(16)==0x5a && !component->arenaBridge().isOpen());
            CHECK(trace.wakes.size()==6 && trace.irqs.size()==12);
            CHECK(trace.clocks.back().hz==168000000 && trace.clocks.back().cfgr==0x980a);
            std::cout<<"timerWrites=";for(const auto& w:trace.writes)std::cout<<w.timer<<":"<<w.offset<<":"<<w.value<<"@"<<w.at<<",";
            std::cout<<"\ntimerClocks=";for(const auto& c:trace.clocks)std::cout<<c.hz<<":"<<c.cfgr<<":"<<c.gate<<":"<<c.reset<<"@"<<c.at<<",";
            std::cout<<"\ntimerWakes=";for(const auto& e:trace.wakes)std::cout<<e.timer<<"@"<<e.at<<",";
            std::cout<<"\ntimerEarly=";for(const auto& e:trace.early)std::cout<<e.timer<<"@"<<e.at<<",";
            std::cout<<"\ntimerIrqs=";for(const auto& [line,at,level]:trace.irqs)std::cout<<line<<":"<<level<<"@"<<at<<",";std::cout<<"\n";
        }).get();
        session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked STM32 timers: timers=2 widths=32,16 updates=3,3 exceptions=44,45 retime=apb-only wfi=1 origin="<<origin<<" leases=retired\n";return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
