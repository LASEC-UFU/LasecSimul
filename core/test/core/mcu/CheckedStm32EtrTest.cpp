// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32CaptureAdapter.hpp"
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
    void writeRegisterAt(uint64_t a,uint64_t v,uint64_t at) override {m_inner->writeRegisterAt(a,v,at);m_trace.writes.push_back({kind()==ModuleKind::Gpio?0u:1u,index(),static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(v),at});}
    uint64_t readRegister(uint64_t a) override {return m_inner->readRegister(a);}
    uint64_t readCheckedAt(uint64_t a,uint64_t at) override {const auto value=m_timed?m_timed->readCheckedAt(a,at):m_inner->readRegister(a);if(kind()==ModuleKind::Timer)m_trace.reads.push_back({index(),static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(value),at});return value;}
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
    AdapterProbe(std::span<const uint8_t> descriptor,Trace& trace):m_inner(makeCheckedStm32CaptureAdapter(descriptor)),m_clock(dynamic_cast<CheckedClockSource*>(m_inner.get())),m_irq(dynamic_cast<CheckedIrqSource*>(m_inner.get())),m_trace(trace){CHECK(m_clock && m_irq);}
    const char* chipId() const override {return m_inner->chipId();}
    QemuLaunchSpec buildLaunchArgs(std::string_view p) const override {return m_inner->buildLaunchArgs(p);}
    std::span<const MemoryRegion> memoryRegions() const override {return m_inner->memoryRegions();}
    std::span<const PinMapping> pinMap() const override {return m_inner->pinMap();}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {
        auto result=m_inner->createModules();for(auto& m:result){if(m->kind()==ModuleKind::Reset)m_rcc=m.get();
            if(m->kind()==ModuleKind::Timer || (m->kind()==ModuleKind::Gpio && m->index()==0))m=std::make_unique<ModuleProbe>(std::move(m),m_trace);
            if(m->kind()==ModuleKind::Timer)m_timers.push_back(m.get());}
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
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t at) override {auto result=m_irq->sampleCheckedIrqs(at);for(const auto& irq:result)if(irq.line==28)m_trace.irqs.emplace_back(irq.line,irq.level,at);return result;}
};

static void cold(std::span<const uint8_t> descriptor){
    auto adapter=makeCheckedStm32CaptureAdapter(descriptor);auto modules=adapter->createModules();
    auto* clock=dynamic_cast<CheckedClockSource*>(adapter.get());auto* input=dynamic_cast<CheckedAcceptedInputs*>(adapter.get());
    auto* gpio=modules[0].get();auto* rcc=modules[11].get();auto* timer=modules[12].get();CHECK(input && clock);clock->startClock(0);
    auto rw=[&](unsigned off,unsigned value){rcc->writeRegisterAt(rcc->memStart()+off,value,0);auto req=clock->prepareClock(0);CHECK(req);clock->finishClock(req->token,true);};
    rw(0x30,0x100001);rw(0x40,3);gpio->writeRegister(gpio->memStart()+32,1);gpio->writeRegister(gpio->memStart(),2);
    timer->writeRegisterAt(timer->memStart()+24,1,0);timer->writeRegisterAt(timer->memStart()+32,1,0);timer->writeRegisterAt(timer->memStart(),1,0);
    CHECK(input->acceptInputs(0));
    gpio->setInputLevel(0,true);gpio->setInputLevel(0,false);CHECK(input->acceptInputs(1));
    timer->onWakeup(125);CHECK(!(dynamic_cast<CheckedTimedModule*>(timer)->readCheckedAt(timer->memStart()+16,125)&2)); // provisional high was never accepted
    gpio->setInputLevel(0,true);CHECK(input->acceptInputs(125));timer->onWakeup(188);
    CHECK(dynamic_cast<CheckedTimedModule*>(timer)->readCheckedAt(timer->memStart()+16,188)&2);CHECK(dynamic_cast<CheckedTimedModule*>(timer)->readCheckedAt(timer->memStart()+52,188)==3);
    CHECK(!(dynamic_cast<CheckedTimedModule*>(timer)->readCheckedAt(timer->memStart()+16,188)&2)); // CCR read clears IF
    gpio->writeRegister(gpio->memStart()+32,2);gpio->setInputLevel(0,false);CHECK(input->acceptInputs(189));
    gpio->setInputLevel(0,true);CHECK(input->acceptInputs(200));timer->onWakeup(250);
    CHECK(!(dynamic_cast<CheckedTimedModule*>(timer)->readCheckedAt(timer->memStart()+16,250)&2)); // wrong AF cannot feed TI1
    clock->stopClock();CHECK(timer->nextWakeupDelayNs(250)==UINT64_MAX);
}

int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==7);const std::wstring mode=argv[6];const bool stop=mode==L"stop",ambiguous=mode==L"ambiguous",binding=mode==L"binding";const uint64_t origin=std::stoull(argv[5]);
        const char* clockMode=std::getenv("LASECSIMUL_LQEMU_CLOCK");const bool unsupported=!clockMode || std::string(clockMode)!="rational";
        mcu::CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(options);cold(image.descriptor);
        Trace trace;auto adapter=std::make_unique<AdapterProbe>(image.descriptor,trace);auto* probe=adapter.get();uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);lease=m.owner;}CHECK(ram);
        auto word=[&](unsigned at){uint32_t v;std::memcpy(&v,ram+at,4);return v;};
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);std::array<components::FixedVolt*,2> sources{};
        session.components().registerFactory("slave",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
        for(unsigned i=0;i<2;++i)session.components().registerFactory(i?"b":"a",[&,i](const ComponentParams&){auto v=std::make_unique<components::FixedVolt>(Pin{"p"},binding && i==0?3.3:0,true);sources[i]=v.get();return v;});
        session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
        session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
        const auto chip=session.addComponent("slave",{});const std::array<uint32_t,2> sourceIndices={session.addComponent("a",{}),session.addComponent("b",{})};
        session.connectWire(chip,"PA0",sourceIndices[0],"p");session.connectWire(chip,"PA1",sourceIndices[1],"p");
        const auto resistor=session.addComponent("r",{}),ground=session.addComponent("g",{});session.connectWire(chip,"PA2",resistor,"p");session.connectWire(resistor,"n",ground,"p");
        auto* component=session.mcuComponentForTesting(chip);unsigned mask=0;uint64_t sampleVersion=0;
        std::shared_ptr<simulation::Scheduler::Timer> sampler;
        sampler=simulation::Scheduler::makeSettledTimer([&]{
            const auto at=session.scheduler().nowNs();const auto v=session.nodeVoltageOfPin(chip,"PA2");CHECK(v<0.1 || v>3.0);const unsigned next=v>3.0;
            if(next!=mask){trace.edges.emplace_back(at,next);mask=next;}
            if(at<origin+75000)session.scheduler().setTimer(sampler,at+1,simulation::LockstepSync::Quiet,++sampleVersion);
        });
        session.scheduler().setRealTimeRate(std::stod(argv[4]));if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
        bool refused=false;try{session.loadCheckedMcuFirmware(chip,std::move(image));}catch(const std::runtime_error&){refused=true;}
        if(unsupported){CHECK(refused);session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked STM32 ETR: startup=unsupported leases=retired\n";return 0;}CHECK(!refused);
        auto edge=[&](uint64_t at,unsigned source,bool high){session.scheduler().scheduleAt(origin+at,[&,source,high]{sources[source]->setVoltage(high?3.3:0);session.scheduler().markDirty(sourceIndices[source]);});};
        if(!binding){
            edge(6003,0,true);edge(6013,0,false);
            for(unsigned i=0;i<16;++i){edge(8003+i*3000,0,true);edge(9253+i*3000,0,false);}
            for(unsigned i=0;i<3;++i){edge(11017+i*18000,1,true);edge(20017+i*18000,1,false);}
        }
        session.scheduler().setTimer(sampler,origin,simulation::LockstepSync::Quiet,++sampleVersion);
        session.scheduler().scheduleAt(origin+(stop?5000:80000),[&]{session.scheduler().pause();});session.scheduler().resume();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        auto paused=[&]{while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}};paused();
        if(stop){session.scheduler().submitOwnerTask([&]{component->stopFirmware();CHECK(lease.expired());}).get();const auto edges=trace.edges.size(),irqs=trace.irqs.size();
            session.scheduler().scheduleAt(origin+80000,[&]{session.scheduler().pause();});session.scheduler().resume();paused();
            session.scheduler().submitOwnerTask([&]{CHECK(trace.edges.size()==edges && trace.irqs.size()==irqs && probe->noWakeups(origin+80000));}).get();session.stopSimulation();std::cout<<"Checked STM32 ETR: stop=1 staleCallbacks=inert leases=retired\n";return 0;}
        session.scheduler().submitOwnerTask([&]{
            if(ambiguous){CHECK(!component->firmwareRunning());CHECK(component->qemuLogs().find("ambiguous timer TI input pads")!=std::string::npos);return;}
            if(!component->firmwareRunning())throw std::runtime_error(component->qemuLogs());
            if(binding){
                CHECK(word(24)==0x55 && trace.edges.size()==2 && trace.edges[0].second==1 && trace.edges[1].second==0);
                uint64_t clearAt=UINT64_MAX;
                for(const auto& w:trace.writes)if(w.kind==1 && w.index==2 && w.offset==28 && w.value==0xe0)clearAt=w.at;
                CHECK(clearAt!=UINT64_MAX && trace.edges[0].first<clearAt);
                CHECK(trace.edges[1].first>=clearAt && trace.edges[1].first-clearAt<=1);
                std::cout<<"bindingClear="<<clearAt-origin<<" bindingHigh="<<trace.edges[0].first-origin<<" bindingLow="<<trace.edges[1].first-origin<<" granularityNs=1\n";
                return;
            }
            std::cout<<"etrRam=";for(unsigned i=0;i<256;++i)std::cout<<word(i*4)<<",";std::cout<<"\n";
            CHECK(word(24)==0x55 && word(16)==0x5a && word(12)==1 && word(0)>0 && word(0)<=48 && trace.irqs.size()==word(0)*2);
            for(unsigned i=0;i<word(0);++i)CHECK(word(44+i*16)==44);
            std::cout<<"etrReads=";for(const auto& r:trace.reads)std::cout<<r.index<<":"<<r.offset<<":"<<r.value<<"@"<<r.at<<",";
            std::cout<<"\netrWrites=";for(const auto& w:trace.writes)std::cout<<w.kind<<":"<<w.index<<":"<<w.offset<<":"<<w.value<<"@"<<w.at<<",";
            std::cout<<"\netrClocks=";for(const auto& c:trace.clocks)std::cout<<c.hz<<":"<<c.cfgr<<":"<<c.gate<<"@"<<c.at<<",";
            std::cout<<"\netrEdges=";for(const auto& [at,level]:trace.edges)std::cout<<level<<"@"<<at<<",";
            std::cout<<"\netrIrqs=";for(const auto& [line,level,at]:trace.irqs)std::cout<<line<<":"<<level<<"@"<<at<<",";std::cout<<"\n";
        }).get();session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked STM32 ETR: circuit=1 accepted=1 irq=28 systick=finish leases=retired\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
