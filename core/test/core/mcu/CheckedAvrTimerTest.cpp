// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedAvrGpioAdapter.hpp"
#include "mcu/lqemu/CheckedEpochSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedIrqAcceptance.hpp"
#include "mcu/lqemu/CheckedSubwordModule.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/passive/Resistor.hpp"
#include "components/passive/Capacitor.hpp"
#include "components/other/Ground.hpp"
#include <cmath>
#include <cerrno>
#include <iostream>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F> static void refused(F action){bool caught=false;try{action();}catch(const std::exception&){caught=true;}CHECK(caught);}
static void module_contract(const std::vector<uint8_t>& descriptor,bool u4){
    auto a=makeCheckedAvrGpioAdapter(descriptor);auto modules=a->createModules();const unsigned n=u4?5:3;
    auto* epoch=dynamic_cast<CheckedEpochSource*>(a.get());auto* irq=dynamic_cast<CheckedIrqSource*>(a.get());
    auto* ack=dynamic_cast<CheckedIrqAcceptance*>(a.get());CHECK(epoch && irq && ack && modules.size()==n+(u4?13u:11u));
    auto* counter=dynamic_cast<CheckedSubwordModule*>(modules[n].get());
    auto* flags=dynamic_cast<CheckedSubwordModule*>(modules[n+1].get());
    auto* mask=dynamic_cast<CheckedSubwordModule*>(modules[n+2].get());CHECK(counter && flags && mask);
    auto read=[&](uint64_t ns){return counter->readCheckedWidth(0x800046,1,ns);};
    auto write=[&](uint64_t ns){counter->writeCheckedWidth(0x800045,1,1,ns);};
    CHECK(counter->supportsCheckedWidth(0x800046,1,false) && !counter->supportsCheckedWidth(0x800046,4,false));
    refused([&]{write(0);});CHECK(modules[n]->nextWakeupDelayNs(0)==QemuModule::kNoWakeup);
    for(uint64_t origin:{UINT64_C(0),UINT64_C(1),UINT64_C(123456789),UINT64_MAX-1000000}){
        for(auto& m:modules)m->reset();epoch->startCheckedEpoch(origin);refused([&]{epoch->startCheckedEpoch(origin);});
        write(origin);CHECK(modules[n]->nextWakeupDelayNs(origin)==63);
        CHECK(modules[n]->nextWakeupDelayNs(origin+62)==1);
        CHECK(modules[n]->nextWakeupDelayNs(origin+1000)==0); // query cannot consume the future edge
        CHECK(read(origin)==0 && read(origin+62)==0 && read(origin+63)==1);
        CHECK(read(origin+124)==1 && read(origin+125)==2);
        refused([&]{read(origin+124);});
        epoch->stopCheckedEpoch();CHECK(modules[n]->nextWakeupDelayNs(origin+125)==QemuModule::kNoWakeup);refused([&]{read(origin+125);});
    }
    for(auto& m:modules)m->reset();epoch->startCheckedEpoch(1000);write(1000);
    counter->writeCheckedWidth(0x800047,4,1,1000);mask->writeCheckedWidth(0x80006e,7,1,1000);
    refused([&]{counter->writeCheckedWidth(0x800044,0x80,1,2000);});CHECK(read(1000)==0);
    refused([&]{counter->writeCheckedWidth(0x800046,0,2,1000);});
    modules[n]->onWakeup(1063);modules[n]->onWakeup(1063);
    const auto levels=irq->sampleCheckedIrqs(1063);CHECK(levels.size()==(u4?17u:14u) && !levels[0].level && !levels[1].level && levels[2].level);
    for(size_t i=3;i<levels.size();++i)CHECK(!levels[i].level);
    CHECK(flags->readCheckedWidth(0x800035,1,1063)==4);
    ack->acceptCheckedIrq(u4?21:14,1063);CHECK(flags->readCheckedWidth(0x800035,1,1063)==0);
    refused([&]{ack->acceptCheckedIrq(0,1063);});
    epoch->stopCheckedEpoch();CHECK(irq->sampleCheckedIrqs(1063).empty());
}
int main(int argc,char** argv){try{
    CHECK(argc==9);const std::string rate=argv[4],scenario=argv[8];const auto origin=std::stoull(argv[5]);const unsigned mode=std::stoul(argv[6]);
    const unsigned rounds=std::stoul(argv[7]);CHECK(rounds && (mode==0 || mode==2 || mode==3 || mode==7));
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    auto first=mcu::loadCheckedFirmwareFile(file);const bool u4=first.model=="atmega32u4";module_contract(first.descriptor,u4);
    auto adapter=makeCheckedAvrGpioAdapter(first.descriptor);plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    session.components().registerFactory("avr",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("c",[](const ComponentParams&){return std::make_unique<components::Capacitor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1e-9);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto chip=session.addComponent("avr",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
    session.connectWire(chip,"PB5",r,"p");session.connectWire(r,"n",g,"p");
    if(scenario=="rc"){const auto c=session.addComponent("c",{});session.connectWire(chip,"PB5",c,"p");session.connectWire(c,"n",g,"p");}
    unsigned completed=0;uint64_t generation=0;
    for(unsigned epoch=0;epoch<rounds;++epoch){
        auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);uint8_t* ram=nullptr;std::weak_ptr<void> lease;std::shared_ptr<void> observationLease;
        for(const auto& m:image.memory)if(m.base==0x800100){ram=static_cast<uint8_t*>(m.host);lease=m.owner;observationLease=m.owner;}CHECK(ram);
        const auto base=origin+epoch*12345;session.scheduler().runUntil(base);
        auto edge=[&](uint64_t cycle){return base+(cycle*125+1)/2;};
        const unsigned firstFlag=(mode==2 || mode==7)?264:2056,period=(mode==2 || mode==7)?256:2048;
        std::exception_ptr failure;std::vector<unsigned> observed;
        auto at=[&](uint64_t ns,std::function<void()> action){session.scheduler().scheduleAt(ns,[&,action]{try{action();}catch(...){failure=std::current_exception();session.scheduler().pause();}});};
        at(edge(firstFlag+3)+1,[&]{CHECK(ram[16]==0);});
        if(scenario!="bad")for(unsigned i=0;i<5;++i){
            const auto admit=firstFlag+period*i+(i&1);
            at(edge(admit+9)-1,[&,i]{CHECK(ram[16]==i);});
            at(edge(admit+9)+1,[&,i]{CHECK(ram[16]==i+1);});
            at(edge(admit+11)-1,[&,i]{
                if(scenario!="rc")CHECK(std::abs(session.nodeVoltageOfPin(chip,"PB5")-((i&1)?5.0*1000/1040:0))<1e-5);
            });
        }
        if(scenario!="bad")for(unsigned i=0;i<5;++i)at(edge(firstFlag+period*i+11+(i&1))+1,[&,i]{
            CHECK(ram[16]==i+1);const auto volts=session.nodeVoltageOfPin(chip,"PB5");
            if(scenario!="rc")CHECK(std::abs(volts-((i&1)?0:5.0*1000/1040))<1e-5);
            else CHECK(std::isfinite(volts));
            observed.push_back(i+1);
        });
        at(edge(firstFlag+period*4+30),[&]{session.scheduler().pause();});
        if(rate=="switch"){
            at(edge(firstFlag)+1,[&]{session.scheduler().setRealTimeRate(3);});
            at(edge(firstFlag+period)+1,[&]{session.scheduler().setRealTimeRate(0);});
        }
        session.scheduler().setRealTimeRate(rate=="switch"?1:std::stod(rate));session.scheduler().pause();session.scheduler().start();
        if(scenario=="legacy"){
            bool rejected=false;try{session.loadCheckedMcuFirmware(chip,std::move(image));}
            catch(const std::exception& e){CHECK(std::string(e.what()).find("startup failed: "+std::to_string(-ENOTSUP))!=std::string::npos);rejected=true;}CHECK(rejected);
            CHECK(!session.mcuComponentForTesting(chip)->firmwareRunning());observationLease.reset();session.stopSimulation();CHECK(lease.expired());++completed;continue;
        }
        const auto identity=session.loadCheckedMcuFirmware(chip,std::move(image));CHECK(identity.launchGeneration>generation);generation=identity.launchGeneration;
        session.scheduler().resume();const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(20);
        while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<until);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        if(failure){session.stopSimulation();std::rethrow_exception(failure);}
        session.scheduler().submitOwnerTask([&]{
            auto* component=session.mcuComponentForTesting(chip);
            if(scenario=="bad")CHECK(!component->firmwareRunning() && component->health()!=PluginHealthStatus::Ok && ram[16]==0 && observed.empty());
            else CHECK((observed==std::vector<unsigned>{1,2,3,4,5}) && ram[16]==5 && component->firmwareRunning() && component->health()==PluginHealthStatus::Ok);
            CHECK(!component->arenaBridge().isOpen());
        }).get();
        observationLease.reset();session.stopSimulation();CHECK(lease.expired());
#ifdef _WIN32
        CHECK(!GetModuleHandleA(argv[1]));
#endif
        ++completed;
    }
    std::cout<<"AVR Timer0 Core: model="<<(u4?"atmega32u4":"atmega328p")<<" mode="<<mode<<" rate="<<rate<<" origin="<<origin<<" scenario="<<scenario<<" epochs="<<completed<<" IRQ="<<((scenario=="bad" || scenario=="legacy")?0:5)<<" acceptedTimestamps=verified reset=local leases=retired\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
