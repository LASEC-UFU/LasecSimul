// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32ClockAdapter.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include "lqemu/chip.h"
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
struct Change {uint64_t hz,at;};
class TracedAdapter final:public IMcuAdapter,public CheckedClockSource,public CheckedIrqSource {
    std::unique_ptr<IMcuAdapter> m_inner;CheckedClockSource* m_clock;CheckedIrqSource* m_irq;
    std::optional<Request> m_request;uint64_t m_at=0;mutable QemuModule* m_rcc=nullptr;
public:
    std::vector<Change> changes;std::vector<std::pair<uint64_t,bool>> ready;
    explicit TracedAdapter(std::span<const uint8_t> image):m_inner(makeCheckedStm32ClockAdapter(image)),m_clock(dynamic_cast<CheckedClockSource*>(m_inner.get())),m_irq(dynamic_cast<CheckedIrqSource*>(m_inner.get())){CHECK(m_clock && m_irq);}
    const char* chipId() const override {return m_inner->chipId();}
    QemuLaunchSpec buildLaunchArgs(std::string_view p) const override {return m_inner->buildLaunchArgs(p);}
    std::span<const MemoryRegion> memoryRegions() const override {return m_inner->memoryRegions();}
    std::span<const PinMapping> pinMap() const override {return m_inner->pinMap();}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {auto modules=m_inner->createModules();m_rcc=modules.back().get();return modules;}
    uint64_t cr() const {return m_rcc->readRegister(m_rcc->memStart());}
    uint64_t next(uint64_t now) const {return m_rcc->nextWakeupDelayNs(now);}
    bool requiresCheckedClock() const override {return true;}
    bool clockBoundaryPending() const override {return m_clock->clockBoundaryPending();}
    std::optional<Request> prepareClock(uint64_t at) override {m_at=at;m_request=m_clock->prepareClock(at);return m_request;}
    void finishClock(uint64_t token,bool success) override {
        m_clock->finishClock(token,success);
        if(success && m_request && m_request->nativeChange)changes.push_back({m_request->hz,m_at});
        m_request.reset();
    }
    void stopClock() override {m_clock->stopClock();}
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t at) override {
        auto result=m_irq->sampleCheckedIrqs(at);for(const auto& irq:result)if(irq.line==5)ready.emplace_back(at,irq.level);return result;
    }
};
static uint64_t timeOf(unsigned target,uint64_t peak=168000000){
    // Independent fixture oracle: integer units of 1/21 ps. One instruction
    // per cycle in this profile; clock writes and readiness charge no cycle.
    uint64_t instant=0,period=1312500;
    for(unsigned cycle=1;cycle<=target;++cycle){
        instant+=period;
        if(cycle==61)period=21000000000000ULL/peak;
        if(cycle==85)period=42000000000000ULL/peak;
        if(cycle==91)period=2625000;
        if(cycle==97)period=1312500;
    }
    return (instant+20999)/21000;
}
static void cold(std::span<const uint8_t> descriptor,unsigned ports=9,uint32_t fixed=0x100000){
    auto adapter=makeCheckedStm32ClockAdapter(descriptor);auto modules=adapter->createModules();CHECK(modules.size()==ports+3);
    auto* clock=dynamic_cast<CheckedClockSource*>(adapter.get());auto* rcc=modules.back().get();auto* gpio=modules.front().get();
    CHECK(clock && clock->requiresCheckedClock() && !clock->clockBoundaryPending());
    const auto base=rcc->memStart();rcc->writeRegisterAt(base+0x30,(fixed|1),0);
    CHECK(rcc->readRegister(base+0x30)==fixed);
    auto request=clock->prepareClock(0);CHECK(request && !request->nativeChange && request->hz==16000000);
    clock->finishClock(request->token,false);CHECK(rcc->readRegister(base+0x30)==fixed);
    rcc->writeRegisterAt(base+0x30,(fixed|1),0);request=clock->prepareClock(0);CHECK(request);
    bool refused=false;try{clock->finishClock(request->token+1,true);}catch(const std::logic_error&){refused=true;}CHECK(refused);
    clock->finishClock(request->token,true);CHECK(rcc->readRegister(base+0x30)==(fixed|1));
    rcc->writeRegisterAt(base+8,0x80,0);request=clock->prepareClock(0);CHECK(request && request->nativeChange && request->hz==8000000);
    CHECK(rcc->readRegister(base+8)==0);clock->finishClock(request->token,false);CHECK(rcc->readRegister(base+8)==0);
    gpio->writeRegister(gpio->memStart(),1);gpio->writeRegister(gpio->memStart()+24,1);CHECK(gpio->outputLevel(0));
    rcc->writeRegisterAt(base+0x10,1,0);request=clock->prepareClock(0);CHECK(request);
    clock->finishClock(request->token,false);CHECK(gpio->outputLevel(0) && rcc->readRegister(base+0x10)==0);
    rcc->writeRegisterAt(base+0x10,1,0);request=clock->prepareClock(0);clock->finishClock(request->token,true);
    CHECK(!gpio->isOutputEnabled(0) && rcc->readRegister(base+0x10)==1);
    auto altered=std::vector<uint8_t>(descriptor.begin(),descriptor.end());LqChipView view{};CHECK(lq_chip_open(&view,altered.data(),altered.size()));
    const auto* cpu=lq_chip_record(&view,LQ_CHIP_CPU,0);const auto at=static_cast<size_t>(cpu-view.image)+8;
    altered.at(at)=0;altered.at(at+1)=0;altered.at(at+2)=0;altered.at(at+3)=0;
    refused=false;try{makeCheckedStm32ClockAdapter(altered);}catch(const std::runtime_error&){refused=true;}CHECK(refused);
    auto put=[](std::vector<uint8_t>& data,size_t at,uint32_t value){for(unsigned i=0;i<4;++i)data.at(at+i)=static_cast<uint8_t>(value>>(8*i));};
    CHECK(lq_chip_open(&view,descriptor.data(),descriptor.size()));
    unsigned negatives=0;size_t hseAt=0;
    for(const auto table:{LQ_CHIP_CLOCK,LQ_CHIP_PARAMETER,LQ_CHIP_IRQ})for(uint32_t i=0;i<lq_chip_count(&view,table);++i){
        const auto* row=lq_chip_record(&view,table,i);size_t at=0;uint32_t value=0;
        if(table==LQ_CHIP_CLOCK && std::string_view(lq_chip_string(&view,lq_chip_word(row,0)))=="HSE"){at=static_cast<size_t>(row-view.image)+8;hseAt=at;}
        if(table==LQ_CHIP_PARAMETER && std::string_view(lq_chip_string(&view,lq_chip_word(row,1)))=="pll-lock-ns")at=static_cast<size_t>(row-view.image)+8;
        if(table==LQ_CHIP_IRQ && std::string_view(lq_chip_string(&view,lq_chip_word(row,2)))=="ready"){at=static_cast<size_t>(row-view.image)+4;value=7;}
        if(!at)continue;altered.assign(descriptor.begin(),descriptor.end());put(altered,at,value);
        refused=false;try{makeCheckedStm32ClockAdapter(altered);}catch(const std::runtime_error&){refused=true;}CHECK(refused);++negatives;
    }
    CHECK(negatives==3 && hseAt);
    altered.assign(descriptor.begin(),descriptor.end());put(altered,hseAt,8000001);
    auto fractional=makeCheckedStm32ClockAdapter(altered);auto fractionalModules=fractional->createModules();
    auto* fclock=dynamic_cast<CheckedClockSource*>(fractional.get());auto* frcc=fractionalModules.back().get();
    frcc->writeRegisterAt(base+8,0xf1,0);request=fclock->prepareClock(0);CHECK(request && request->hz==31250);fclock->finishClock(request->token,true);
    frcc->writeRegisterAt(base,0x10083,0);request=fclock->prepareClock(0);CHECK(request && !request->nativeChange);fclock->finishClock(request->token,true);
    frcc->onWakeup(1000);CHECK(fclock->clockBoundaryPending());
    refused=false;try{fclock->prepareClock(1000);}catch(const std::runtime_error&){refused=true;}CHECK(refused);
    CHECK(frcc->readRegister(base+8)==0xf1); // no false SWS publication for fractional native Hz
}
int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==6 || argc==7 || argc==11);const uint64_t peak=argc==11?std::stoull(argv[7]):168000000;const unsigned ports=argc==11?std::stoul(argv[8]):9,pins=argc==11?std::stoul(argv[9]):51;const uint32_t fixed=argc==11?std::stoul(argv[10]):0x100000;const bool irq=argc>=7 && std::wstring_view(argv[6])==L"irq",stop=argc>=7 && std::wstring_view(argv[6])==L"stop",bad=argc>=7 && std::wstring_view(argv[6])==L"bad-pll";const uint64_t origin=std::stoull(argv[5]);
        const char* mode=std::getenv("LASECSIMUL_LQEMU_CLOCK");
        const bool unsupported=(argc>=7 && std::wstring_view(argv[6])==L"unsupported") || !mode || std::string(mode)!="rational";
        mcu::CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];
        auto image=mcu::loadCheckedFirmwareFile(options);cold(image.descriptor,ports,fixed);
        auto adapter=std::make_unique<TracedAdapter>(image.descriptor);auto* trace=adapter.get();
        CHECK(adapter->memoryRegions().size()==ports+3 && adapter->pinMap().size()==pins);
        uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);lease=m.owner;}CHECK(ram);
        auto word=[&](unsigned at){uint32_t value;std::memcpy(&value,ram+at,4);return value;};
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
        session.components().registerFactory("stm32-clock",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
        session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
        session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
        const auto chip=session.addComponent("stm32-clock",{}),resistor=session.addComponent("r",{}),ground=session.addComponent("g",{});
        session.connectWire(chip,"PA0",resistor,"p");session.connectWire(resistor,"n",ground,"p");
        auto* component=session.mcuComponentForTesting(chip);
        unsigned observed=0;
        if(!unsupported && !irq && !stop && !bad){
            for(const unsigned cycle:{83,89,95,101})session.scheduler().scheduleAt(origin+timeOf(cycle,peak)+1,[&,cycle]{
                const double v=session.nodeVoltageOfPin(chip,"PA0");CHECK(cycle==83 || cycle==95?v>3.0:v<0.1);++observed;
            });
        }
        session.scheduler().setRealTimeRate(std::stod(argv[4]));if(origin)session.scheduler().runUntil(origin);
        session.scheduler().pause();session.scheduler().start();
        bool refused=false;try{session.loadCheckedMcuFirmware(chip,std::move(image));}catch(const std::runtime_error&){refused=true;}
        if(unsupported){
            CHECK(refused);session.scheduler().submitOwnerTask([&]{CHECK(component->health()==PluginHealthStatus::Faulted && trace->changes.empty());}).get();
            session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked STM32 clock: startup=unsupported leases=retired\n";return 0;
        }
        CHECK(!refused);session.scheduler().scheduleAt(origin+(stop?1500:20000),[&]{session.scheduler().pause();});session.scheduler().resume();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
        while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        if(bad){
            session.scheduler().submitOwnerTask([&]{CHECK(!component->firmwareRunning() && component->health()==PluginHealthStatus::Faulted && component->qemuLogs().find("unsupported checked RCC clock/peripheral change")!=std::string::npos);CHECK(trace->changes.empty() && trace->cr()==0x83 && lease.expired());}).get();
            session.stopSimulation();std::cout<<"Checked STM32 clock: invalidPll=refused registers=unpublished health=faulted leases=retired\n";return 0;
        }
        if(stop){
            session.scheduler().submitOwnerTask([&]{CHECK(component->firmwareRunning() && !(trace->cr()&0x02020000));component->stopFirmware();CHECK(!component->firmwareRunning() && lease.expired());}).get();
            session.scheduler().scheduleAt(origin+20000,[&]{session.scheduler().pause();});session.scheduler().resume();
            while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
            session.scheduler().submitOwnerTask([&]{CHECK(!(trace->cr()&0x02020000) && trace->changes.empty() && trace->ready.empty() && trace->next(origin+20000)==UINT64_MAX && !trace->clockBoundaryPending());}).get();
            session.stopSimulation();std::cout<<"Checked STM32 clock: stopBeforeReady=1 deadlines=cancelled staleCallbacks=inert leases=retired\n";return 0;
        }
        session.scheduler().submitOwnerTask([&]{
            if(!component->firmwareRunning())throw std::runtime_error(component->qemuLogs());
            CHECK(!component->arenaBridge().isOpen() && word(16)==0x5a);
            if(irq){
                CHECK(word(0)==2 && word(4)==21 && word(24)==1 && word(28)==15);
                CHECK((word(8)&16) && trace->changes.size()==1 && trace->changes[0].hz==peak);
                CHECK(trace->ready.size()==4 && trace->ready[0].second && !trace->ready[1].second && trace->ready[2].second && !trace->ready[3].second);
                CHECK(trace->ready[2].first-trace->ready[0].first>=1900 && trace->ready[2].first-trace->ready[0].first<=2100);
            }else{
                CHECK(observed==4 && word(0)==0x940a && word(4)==0x948a && word(8)==0x9405 && word(12)==0x9400);
                CHECK(trace->changes.size()==4);const uint64_t hz[]={peak,peak/2,8000000,16000000};const unsigned cycles[]={61,85,91,97};
                for(unsigned i=0;i<4;++i)CHECK(trace->changes[i].hz==hz[i] && trace->changes[i].at==origin+timeOf(cycles[i],peak));
            }
            std::cout<<"clockTrace=";for(const auto& c:trace->changes)std::cout<<c.hz<<"@"<<c.at<<",";
            std::cout<<" readyTrace=";for(const auto& e:trace->ready)std::cout<<e.second<<"@"<<e.first<<",";std::cout<<"\n";
        }).get();
        session.stopSimulation();CHECK(lease.expired());
        std::cout<<"Checked STM32 clock: readiness=scheduled sws=committed phase=preserved pins="<<observed<<" irq="<<irq<<" systick="<<irq<<" origin="<<origin<<" leases=retired\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
