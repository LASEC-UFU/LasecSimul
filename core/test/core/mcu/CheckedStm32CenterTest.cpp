// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32PwmAdapter.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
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
class AdapterProbe final:public IMcuAdapter,public CheckedClockSource,public CheckedIrqSource {
    std::unique_ptr<IMcuAdapter> m_inner;CheckedClockSource* m_clock;CheckedIrqSource* m_irq;Trace& m_trace;
    mutable QemuModule* m_rcc=nullptr;mutable std::vector<QemuModule*> m_timers;
    std::optional<Request> m_request;uint64_t m_at=0;
public:
    AdapterProbe(std::span<const uint8_t> descriptor,Trace& trace):m_inner(makeCheckedStm32PwmAdapter(descriptor)),m_clock(dynamic_cast<CheckedClockSource*>(m_inner.get())),m_irq(dynamic_cast<CheckedIrqSource*>(m_inner.get())),m_trace(trace){CHECK(m_clock && m_irq);}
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
    auto adapter=makeCheckedStm32PwmAdapter(descriptor);auto modules=adapter->createModules();CHECK(modules.size()==14);
    auto* clock=dynamic_cast<CheckedClockSource*>(adapter.get());auto* gpio=modules[0].get();auto* rcc=modules[11].get();auto* timer=modules[12].get();clock->startClock(0);
    auto rw=[&](uint32_t at,uint32_t value){rcc->writeRegisterAt(rcc->memStart()+at,value,0);auto request=clock->prepareClock(0);CHECK(request);clock->finishClock(request->token,true);};
    rw(0x30,0x100001);rw(0x40,3);gpio->writeRegister(gpio->memStart()+32,1);gpio->writeRegister(gpio->memStart(),2);
    timer->writeRegisterAt(timer->memStart()+24,0x60,0);timer->writeRegisterAt(timer->memStart()+52,3,0);timer->writeRegisterAt(timer->memStart()+32,1,0);
    CHECK(gpio->isOutputEnabled(0) && gpio->outputLevel(0));
    gpio->writeRegister(gpio->memStart()+20,0);CHECK(gpio->outputLevel(0));
    gpio->writeRegister(gpio->memStart()+4,1);CHECK(!gpio->isOutputEnabled(0) && gpio->outputLevel(0));
    gpio->writeRegister(gpio->memStart()+12,1);CHECK(gpio->pullState(0)==QemuModule::PullState::Up);
    timer->writeRegisterAt(timer->memStart()+24,0x40,0);CHECK(gpio->isOutputEnabled(0) && !gpio->outputLevel(0));
    gpio->writeRegister(gpio->memStart()+32,2);CHECK(!gpio->isOutputEnabled(0)); // TIM5 is not a selected producer.
    gpio->writeRegister(gpio->memStart()+32,1);rw(0x40,2);CHECK(gpio->isOutputEnabled(0));rw(0x40,3);rw(0x20,1);CHECK(!gpio->isOutputEnabled(0));
    LqChipView view{};CHECK(lq_chip_open(&view,descriptor.data(),descriptor.size()));const uint8_t* route=nullptr;
    for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PIN);++i){const auto* row=lq_chip_record(&view,LQ_CHIP_PIN,i);
        if(lq_chip_word(row,1)==1 && std::string_view(lq_chip_string(&view,lq_chip_word(row,0)))=="PA0" && std::string_view(lq_chip_string(&view,lq_chip_word(row,3)))=="ch1")route=row;}
    CHECK(route);auto bytes=std::vector<uint8_t>(descriptor.begin(),descriptor.end());const size_t at=static_cast<size_t>(route-view.image)+4;bytes.at(at)=16;
    bool rejected=false;try{makeCheckedStm32PwmAdapter(bytes);}catch(const std::runtime_error&){rejected=true;}CHECK(rejected);
}
int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==7);const std::wstring modeName=argv[6];const bool stop=modeName==L"stop",compare=modeName.starts_with(L"cms");const uint64_t origin=std::stoull(argv[5]);
        const char* mode=std::getenv("LASECSIMUL_LQEMU_CLOCK");const bool unsupported=!mode || std::string(mode)!="rational";
        mcu::CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(options);cold(image.descriptor);
        Trace trace;auto adapter=std::make_unique<AdapterProbe>(image.descriptor,trace);auto* probe=adapter.get();uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);lease=m.owner;}CHECK(ram);
        auto word=[&](unsigned at){uint32_t v;std::memcpy(&v,ram+at,4);return v;};
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
        session.components().registerFactory("pwm",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
        session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
        session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
        const auto chip=session.addComponent("pwm",{}),ground=session.addComponent("g",{});const std::array<const char*,3> pins={"PA0","PA1","PA6"};
        for(const auto* pin:pins){const auto resistor=session.addComponent("r",{});session.connectWire(chip,pin,resistor,"p");session.connectWire(resistor,"n",ground,"p");}
        auto* component=session.mcuComponentForTesting(chip);unsigned mask=0;uint64_t sampleVersion=0;
        std::shared_ptr<simulation::Scheduler::Timer> sampler;
        sampler=simulation::Scheduler::makeSettledTimer([&]{
            const uint64_t at=session.scheduler().nowNs();unsigned next=0;
            for(unsigned i=0;i<pins.size();++i){const double v=session.nodeVoltageOfPin(chip,pins[i]);CHECK(v<0.1 || v>3.0);if(v>3.0)next|=1u<<i;}
            if(next!=mask){trace.edges.emplace_back(at,next);mask=next;}
            if(at<origin+25000)session.scheduler().setTimer(sampler,at+1,simulation::LockstepSync::Quiet,++sampleVersion);
        });
        session.scheduler().setRealTimeRate(std::stod(argv[4]));if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
        bool refused=false;try{session.loadCheckedMcuFirmware(chip,std::move(image));}catch(const std::runtime_error&){refused=true;}
        if(unsupported){CHECK(refused);session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked STM32 center: startup=unsupported leases=retired\n";return 0;}
        CHECK(!refused);session.scheduler().setTimer(sampler,origin,simulation::LockstepSync::Quiet,++sampleVersion);
        session.scheduler().scheduleAt(origin+(stop?3000:30000),[&]{session.scheduler().pause();});session.scheduler().resume();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        auto paused=[&]{while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}};paused();
        if(stop){
            const size_t before=trace.edges.size();session.scheduler().submitOwnerTask([&]{component->stopFirmware();CHECK(lease.expired());}).get();
            session.scheduler().scheduleAt(origin+30000,[&]{session.scheduler().pause();});session.scheduler().resume();paused();
            session.scheduler().submitOwnerTask([&]{CHECK(trace.edges.size()==before && probe->noWakeups(origin+30000));}).get();
            session.stopSimulation();std::cout<<"Checked STM32 center: stop=1 output=held staleCallbacks=inert leases=retired\n";return 0;
        }
        session.scheduler().submitOwnerTask([&]{
            if(!component->firmwareRunning())throw std::runtime_error(component->qemuLogs());
            CHECK(word(0)==3 && word(4)==44 && word(16)==0x5a && (word(8)&(compare?2:1)) && trace.edges.size()>8 && trace.irqs.size()==6);
            CHECK((word(20)&0x43)==((mask&3)|((mask&4)<<4)));
            std::cout<<"centerReads=";for(const auto& r:trace.reads)std::cout<<r.index<<":"<<r.offset<<":"<<r.value<<"@"<<r.at<<",";std::cout<<"\n";
            std::cout<<"centerWrites=";for(const auto& w:trace.writes)std::cout<<w.kind<<":"<<w.index<<":"<<w.offset<<":"<<w.value<<"@"<<w.at<<",";
            std::cout<<"\ncenterClocks=";for(const auto& c:trace.clocks)std::cout<<c.hz<<":"<<c.cfgr<<":"<<c.gate<<"@"<<c.at<<",";
            std::cout<<"\ncenterEdges=";for(const auto& [at,level]:trace.edges)std::cout<<level<<"@"<<at<<",";
            std::cout<<"\ncenterIrqs=";for(const auto& [line,level,at]:trace.irqs)std::cout<<line<<":"<<level<<"@"<<at<<",";std::cout<<"\n";
        }).get();session.stopSimulation();CHECK(lease.expired());
        std::cout<<"Checked STM32 center: pins=3 pwm1=2 pwm2=1 irq="<<(compare?"compare":"update")<<" ccr=preloaded circuit=1 idr=physical origin="<<origin<<" leases=retired\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
