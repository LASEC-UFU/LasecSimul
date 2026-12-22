// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32UsartAdapter.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "components/sources/FixedVolt.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include "lqemu/chip.h"
#include <array>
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
    struct Write {uint32_t kind,index,offset,value;uint64_t at;};
    struct Read {uint32_t index,offset,value;uint64_t at;};
    std::vector<Read> reads;
    struct Clock {uint64_t at,hz,cfgr,gate;};
    std::vector<Write> writes;std::vector<Clock> clocks;
    std::vector<std::pair<uint64_t,unsigned>> edges;
    std::vector<std::tuple<uint32_t,bool,uint64_t>> irqs;
};
class ModuleProbe final:public QemuModule,public CheckedTimedModule {
    std::unique_ptr<QemuModule> m_inner;CheckedTimedModule* m_timed;Trace& m_trace;
public:
    ModuleProbe(std::unique_ptr<QemuModule> inner,Trace& trace):QemuModule(inner->kind(),inner->index(),inner->memStart(),inner->memEnd()),m_inner(std::move(inner)),m_timed(dynamic_cast<CheckedTimedModule*>(m_inner.get())),m_trace(trace){}
    void reset() override {m_inner->reset();}
    void writeRegister(uint64_t a,uint64_t v) override {m_inner->writeRegister(a,v);}
    void writeRegisterAt(uint64_t a,uint64_t v,uint64_t at) override {m_inner->writeRegisterAt(a,v,at);m_trace.writes.push_back({kind()==ModuleKind::Gpio?0u:2u,index(),static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(v),at});}
    uint64_t readRegister(uint64_t a) override {return m_inner->readRegister(a);}
    uint64_t readCheckedAt(uint64_t a,uint64_t at) override {const auto value=m_timed?m_timed->readCheckedAt(a,at):m_inner->readRegister(a);if(kind()==ModuleKind::Usart)m_trace.reads.push_back({index(),static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(value),at});return value;}
    bool isOutputEnabled(uint32_t bit) const override {return m_inner->isOutputEnabled(bit);}
    bool outputLevel(uint32_t bit) const override {return m_inner->outputLevel(bit);}
    PullState pullState(uint32_t bit) const override {return m_inner->pullState(bit);}
    void setInputLevel(uint32_t bit,bool level) override {m_inner->setInputLevel(bit,level);}
    uint64_t nextWakeupDelayNs(uint64_t now) const override {return m_inner->nextWakeupDelayNs(now);}
    void onWakeup(uint64_t at) override {m_inner->onWakeup(at);}
};
class AdapterProbe final:public IMcuAdapter,public CheckedClockSource,public CheckedIrqSource,public CheckedAcceptedInputs {
    std::unique_ptr<IMcuAdapter> m_inner;CheckedClockSource* m_clock;CheckedIrqSource* m_irq;Trace& m_trace;
    mutable QemuModule* m_rcc=nullptr;mutable std::vector<QemuModule*> m_timers;
    std::optional<Request> m_request;uint64_t m_at=0;
public:
    AdapterProbe(std::span<const uint8_t> descriptor,Trace& trace):m_inner(makeCheckedStm32UsartAdapter(descriptor)),m_clock(dynamic_cast<CheckedClockSource*>(m_inner.get())),m_irq(dynamic_cast<CheckedIrqSource*>(m_inner.get())),m_trace(trace){CHECK(m_clock && m_irq);}
    const char* chipId() const override {return m_inner->chipId();}
    QemuLaunchSpec buildLaunchArgs(std::string_view p) const override {return m_inner->buildLaunchArgs(p);}
    std::span<const MemoryRegion> memoryRegions() const override {return m_inner->memoryRegions();}
    std::span<const PinMapping> pinMap() const override {return m_inner->pinMap();}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {
        auto result=m_inner->createModules();for(auto& m:result){if(m->kind()==ModuleKind::Reset)m_rcc=m.get();
            if(m->kind()==ModuleKind::Usart || m->kind()==ModuleKind::Gpio)m=std::make_unique<ModuleProbe>(std::move(m),m_trace);
            if(m->kind()==ModuleKind::Usart)m_timers.push_back(m.get());}
        return result;
    }
    bool usesAcceptedInputs() const override {return true;}
    bool acceptInputs(uint64_t at) override {return dynamic_cast<CheckedAcceptedInputs*>(m_inner.get())->acceptInputs(at);}
    bool requiresCheckedClock() const override {return true;}
    void startClock(uint64_t at) override {m_clock->startClock(at);m_trace.clocks.push_back({at,16000000,0,0});}
    bool clockBoundaryPending() const override {return m_clock->clockBoundaryPending();}
    std::optional<Request> prepareClock(uint64_t at) override {m_at=at;m_request=m_clock->prepareClock(at);return m_request;}
    void finishClock(uint64_t token,bool success) override {
        m_clock->finishClock(token,success);
        if(success && m_request){const uint64_t base=m_rcc->memStart();const Trace::Clock now{m_at,m_request->hz,m_rcc->readRegister(base+8),m_rcc->readRegister(base+0x40)};
            const auto& old=m_trace.clocks.back();if(now.hz!=old.hz || now.cfgr!=old.cfgr || now.gate!=old.gate)m_trace.clocks.push_back(now);}
        m_request.reset();
    }
    void stopClock() override {m_clock->stopClock();}
    bool noWakeups(uint64_t at) const {for(auto* t:m_timers)if(t->nextWakeupDelayNs(at)!=UINT64_MAX)return false;return true;}
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t at) override {auto result=m_irq->sampleCheckedIrqs(at);for(const auto& irq:result)if((irq.line==38 || irq.line==39))m_trace.irqs.emplace_back(irq.line,irq.level,at);return result;}
};

static void coldPair(std::span<const uint8_t> descriptor){
    auto adapter=makeCheckedStm32UsartAdapter(descriptor);auto modules=adapter->createModules();CHECK(modules.size()==16);
    auto* clock=dynamic_cast<CheckedClockSource*>(adapter.get());clock->startClock(0);auto* rcc=modules[11].get();
    auto change=[&](unsigned reg,unsigned value,uint64_t at){rcc->writeRegisterAt(rcc->memStart()+reg,value,at);auto req=clock->prepareClock(at);CHECK(req && !req->nativeChange);clock->finishClock(req->token,true);};
    change(0x40,0x60003,0);
    for(unsigned i=0;i<2;++i){auto* u=modules[14+i].get();CHECK(u->index()==2+i);u->writeRegisterAt(u->memStart()+8,i?32:17,0);u->writeRegisterAt(u->memStart()+12,0x2008,0);}
    CHECK(modules[14]->nextWakeupDelayNs(0)==10625 && modules[15]->nextWakeupDelayNs(0)==20000);
    change(0x40,0x20003,1000);CHECK(modules[15]->nextWakeupDelayNs(1000)==UINT64_MAX);
    change(0x40,0x60003,5000);CHECK(modules[14]->nextWakeupDelayNs(5000)==5625 && modules[15]->nextWakeupDelayNs(5000)==19000);
    change(0x20,0x40000,6000);change(0x20,0,6001);
    CHECK(dynamic_cast<CheckedTimedModule*>(modules[14].get())->readCheckedAt(modules[14]->memStart()+8,6001)==17);
    CHECK(dynamic_cast<CheckedTimedModule*>(modules[15].get())->readCheckedAt(modules[15]->memStart()+8,6001)==0);
    CHECK(modules[14]->nextWakeupDelayNs(6001)==4624 && modules[15]->nextWakeupDelayNs(6001)==UINT64_MAX);clock->stopClock();
}
int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==7);const std::wstring mode=argv[6];const bool stop=mode==L"stop",bad=mode==L"ambiguous",wrong=mode==L"wrong-af";const uint64_t origin=std::stoull(argv[5]);
        const char* clockMode=std::getenv("LASECSIMUL_LQEMU_CLOCK");const bool unsupported=mode==L"unsupported" || !clockMode || std::string(clockMode)!="rational";
        mcu::CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(options);coldPair(image.descriptor);
        Trace trace;auto adapter=std::make_unique<AdapterProbe>(image.descriptor,trace);auto* probe=adapter.get();uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);lease=m.owner;}CHECK(ram);
        auto word=[&](unsigned at){uint32_t v;std::memcpy(&v,ram+at,4);return v;};
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
        session.components().registerFactory("serial",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
        session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
        session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
        const auto chip=session.addComponent("serial",{}),ground=session.addComponent("g",{}),resistor=session.addComponent("r",{});
        session.connectWire(chip,"PA2",chip,"PB11");
        session.connectWire(chip,"PB10",chip,"PA3");const auto back=session.addComponent("r",{});session.connectWire(chip,"PB10",back,"p");session.connectWire(back,"n",ground,"p");session.connectWire(chip,"PA2",resistor,"p");session.connectWire(resistor,"n",ground,"p");
        auto* component=session.mcuComponentForTesting(chip);unsigned mask=0;uint64_t version=0;std::shared_ptr<simulation::Scheduler::Timer> sampler;
        sampler=simulation::Scheduler::makeSettledTimer([&]{const auto at=session.scheduler().nowNs();unsigned level=0;for(unsigned i=0;i<2;++i){const auto v=session.nodeVoltageOfPin(chip,i?"PB10":"PA2");CHECK(v<0.1 || v>3.0);if(v>3.0)level|=1u<<i;}
            if(level!=mask){trace.edges.emplace_back(at,level);mask=level;}
            if(at<origin+180000)session.scheduler().setTimer(sampler,at+1,simulation::LockstepSync::Quiet,++version);
        });
        session.scheduler().setRealTimeRate(std::stod(argv[4]));if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
        bool refused=false;try{session.loadCheckedMcuFirmware(chip,std::move(image));}catch(const std::runtime_error&){refused=true;}
        if(unsupported){CHECK(refused);session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked STM32 USART pair: startup=unsupported leases=retired\n";return 0;}CHECK(!refused);
        session.scheduler().setTimer(sampler,origin,simulation::LockstepSync::Quiet,++version);
        session.scheduler().scheduleAt(origin+(stop?35000:200000),[&]{session.scheduler().pause();});session.scheduler().resume();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        auto paused=[&]{while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}};paused();
        if(stop){CHECK(word(0)+word(4)>0 && word(0)+word(4)<6);session.scheduler().submitOwnerTask([&]{component->stopFirmware();CHECK(lease.expired());}).get();const auto edges=trace.edges.size(),irqs=trace.irqs.size();
            session.scheduler().scheduleAt(origin+200000,[&]{session.scheduler().pause();});session.scheduler().resume();paused();
            session.scheduler().submitOwnerTask([&]{CHECK(trace.edges.size()==edges && trace.irqs.size()==irqs && probe->noWakeups(origin+200000));}).get();session.stopSimulation();std::cout<<"Checked STM32 USART pair: stop=1 staleCallbacks=inert leases=retired\n";return 0;}
        session.scheduler().submitOwnerTask([&]{
            if(bad){CHECK(!component->firmwareRunning());CHECK(component->qemuLogs().find("ambiguous USART RX pads")!=std::string::npos);return;}
            if(!component->firmwareRunning())throw std::runtime_error(component->qemuLogs());
            if(wrong){CHECK(word(24)==0x55 && !word(0) && !word(4) && !word(16) && trace.irqs.empty());return;}
            CHECK(word(24)==0x55 && word(16)==0x5a && word(0)==3 && word(4)==3 && trace.irqs.size()==12);
            const unsigned dataMask=mode==L"e72"?127:mode==L"n905"?511:255;
            for(unsigned i=0;i<3;++i){const unsigned sent=(i==0?0x55:i==1?0xa6:0x1ff)&dataMask;CHECK((word(32+i*8)&47)==32 && (word(64+i*8)&47)==32);CHECK(word(68+i*8)==sent && word(36+i*8)==(sent^0x5a));}
            std::cout<<"pairRam=";for(unsigned i=0;i<32;++i)std::cout<<word(i*4)<<",";
            std::cout<<"\npairWrites=";for(const auto& w:trace.writes)std::cout<<w.kind<<":"<<w.index<<":"<<w.offset<<":"<<w.value<<"@"<<w.at<<",";
            std::cout<<"\npairReads=";for(const auto& r:trace.reads)std::cout<<r.index<<":"<<r.offset<<":"<<r.value<<"@"<<r.at<<",";
            std::cout<<"\npairClocks=";for(const auto& c:trace.clocks)std::cout<<c.hz<<":"<<c.cfgr<<":"<<c.gate<<"@"<<c.at<<",";
            std::cout<<"\npairEdges=";for(const auto& [at,level]:trace.edges)std::cout<<level<<"@"<<at<<",";
            std::cout<<"\npairIrqs=";for(const auto& [line,level,at]:trace.irqs)std::cout<<line<<":"<<level<<"@"<<at<<",";std::cout<<"\n";
        }).get();session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked STM32 USART pair: circuit=1 accepted=1 irq=38,39 fullDuplex=physical leases=retired\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
