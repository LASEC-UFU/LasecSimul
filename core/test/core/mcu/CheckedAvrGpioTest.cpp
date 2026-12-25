// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedAvrGpioAdapter.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "mcu/lqemu/CheckedFirmwareProfile.hpp"
#include "mcu/lqemu/CheckedSubwordModule.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/sources/FixedVolt.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include "lqemu/chip.h"
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F> static void refused(F action,const char* text=nullptr){bool rejected=false;try{action();}catch(const std::exception& e){if(text)CHECK(std::string(e.what()).find(text)!=std::string::npos);rejected=true;}CHECK(rejected);}
static void module_contract(const std::vector<uint8_t>& descriptor,bool u4){
    auto copy=descriptor;auto adapter=makeCheckedAvrGpioAdapter(copy);copy.assign(copy.size(),0);
    auto* accepted=dynamic_cast<CheckedAcceptedInputs*>(adapter.get());auto* profile=dynamic_cast<CheckedFirmwareProfile*>(adapter.get());
    CHECK(accepted && profile && accepted->usesAcceptedInputs() && profile->acceptsCheckedDescriptor(descriptor) && !profile->acceptsCheckedDescriptor(copy));
    CHECK(profile->independentCheckedSessions() && adapter->memoryRegions().size()==(u4?18u:14u) && adapter->pinMap().size()==(u4?26u:23u));
    refused([&]{adapter->buildLaunchArgs("unused");});
    auto modules=adapter->createModules();auto* gpio=dynamic_cast<CheckedSubwordModule*>(modules[0].get());CHECK(gpio);
    CHECK(gpio->supportsCheckedWidth(0x800023,1,false) && !gpio->supportsCheckedWidth(0x800023,2,false));
    refused([&]{modules[0]->readRegister(0x800023);});refused([&]{gpio->readCheckedWidth(0x800023,2,0);});
    auto write=[&](unsigned reg,unsigned value,uint64_t at){gpio->writeCheckedWidth(0x800023+reg,value,1,at);};
    auto pin=[&](uint64_t at){return gpio->readCheckedWidth(0x800023,1,at);};
    write(2,32,1);double volts=-1,ohms=-1;CHECK(modules[0]->pinAnalog(5,volts,ohms) && volts==5 && ohms==30000 && !modules[0]->isOutputEnabled(5));
    modules[0]->setInputVoltageAt(5,5,10);CHECK(!(pin(10)&32));CHECK(accepted->acceptInputs(10) && (pin(10)&32));
    modules[0]->setInputVoltageAt(5,0,20);CHECK(pin(20)&32);CHECK(accepted->acceptInputs(20) && !(pin(20)&32));
    write(1,32,21);CHECK(modules[0]->pinAnalog(5,volts,ohms) && volts==5 && ohms==40 && modules[0]->isOutputEnabled(5));
    modules[0]->setInputVoltageAt(5,4.8,22);CHECK(accepted->acceptInputs(22) && (pin(22)&32));
    modules[0]->setInputVoltageAt(5,1,23);CHECK(accepted->acceptInputs(23) && !(pin(23)&32)); // actual pad, not PORT latch
    write(0,32,24);CHECK(!modules[0]->outputLevel(5) && modules[0]->pinAnalog(5,volts,ohms) && volts==0 && ohms==40);
    modules[0]->setInputVoltageAt(0,5,100);accepted->acceptInputs(30);CHECK(!(pin(30)&1));accepted->acceptInputs(100);CHECK(!(pin(100)&1));
    modules[0]->setInputVoltageAt(0,2.5,101);CHECK(accepted->acceptInputs(101) && (pin(101)&1));
    refused([&]{accepted->acceptInputs(100);});refused([&]{modules[0]->setInputVoltageAt(0,std::numeric_limits<double>::quiet_NaN(),102);});
    refused([&]{modules[0]->setInputVoltageAt(8,5,102);});refused([&]{write(0,256,102);});
    for(auto& m:modules)m->reset();CHECK(!pin(0) && !modules[0]->isOutputEnabled(5));
    refused([&]{makeCheckedAvrGpioAdapter(copy);});
}
int main(int argc,char** argv){
    try{
        CHECK(argc==6);const std::string rate=argv[4];const uint64_t origin=std::stoull(argv[5]);
        mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
        auto first=mcu::loadCheckedFirmwareFile(file);const bool u4=first.model=="atmega32u4";module_contract(first.descriptor,u4);
        auto adapter=makeCheckedAvrGpioAdapter(first.descriptor);
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
        session.components().registerFactory("avr-gpio",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
        session.components().registerFactory("v",[](const ComponentParams&){return std::make_unique<components::FixedVolt>(Pin{"p"},5.0,true);});
        session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
        session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
        const auto chip=session.addComponent("avr-gpio",{}),v=session.addComponent("v",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
        session.connectWire(chip,"PB0",v,"p");session.connectWire(chip,"PB5",r,"p");session.connectWire(r,"n",g,"p");
        uint64_t generation=0;unsigned completed=0;
        for(unsigned epoch=0;epoch<2;++epoch){
            auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);uint8_t* ram=nullptr;std::weak_ptr<void> lease;
            for(const auto& map:image.memory)if(map.base==0x800100){ram=static_cast<uint8_t*>(map.host);lease=map.owner;}CHECK(ram);
            if(origin)session.scheduler().runUntil(origin);
            auto edge=[&](uint64_t cycle){return origin+(cycle*1000000000+16000000-1)/16000000;};
            std::vector<unsigned> observed;std::exception_ptr failure;
            auto at=[&](uint64_t when,std::function<void()> action){session.scheduler().scheduleAt(when,[&,action]{try{action();}catch(...){failure=std::current_exception();session.scheduler().pause();}});};
            for(unsigned cycle:{3u,10u,15u})at(edge(cycle)+1,[&,cycle]{
                const double value=session.nodeVoltageOfPin(chip,"PB5");
                CHECK(cycle==10?std::abs(value)<1e-6:std::abs(value-5.0*1000/1040)<1e-5);observed.push_back(cycle);
            });
            at(edge(24),[&]{session.scheduler().pause();});
            if(rate=="switch"){at(origin+100,[&]{session.scheduler().setRealTimeRate(3);});at(origin+900,[&]{session.scheduler().setRealTimeRate(0);});}
            session.scheduler().setRealTimeRate(rate=="switch"?1:std::stod(rate));session.scheduler().pause();session.scheduler().start();
            if(!epoch){
                auto wrong=image;LqChipView view{};CHECK(lq_chip_open(&view,wrong.descriptor.data(),wrong.descriptor.size()));
                const auto* cpu=lq_chip_record(&view,LQ_CHIP_CPU,0);wrong.descriptor[size_t(cpu-view.image)+16]=1;
                refused([&]{session.loadCheckedMcuFirmware(chip,std::move(wrong));},"adapter");
                refused([&]{session.loadCheckedMcuFirmwareGroup({{chip,image}});},"independent");
                CHECK(!session.mcuComponentForTesting(chip)->firmwareRunning());
            }
            const auto identity=session.loadCheckedMcuFirmware(chip,std::move(image));CHECK(identity.launchGeneration>generation);generation=identity.launchGeneration;
            session.scheduler().resume();const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
            while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
            if(failure){session.stopSimulation();std::rethrow_exception(failure);}
            session.scheduler().submitOwnerTask([&]{
                CHECK((observed==std::vector<unsigned>{3,10,15}));CHECK(ram[16]==0x21 && ram[17]==1 && ram[18]==0x21);
                auto* component=session.mcuComponentForTesting(chip);CHECK(component->firmwareRunning() && component->health()==PluginHealthStatus::Ok && !component->arenaBridge().isOpen());
            }).get();
            session.stopSimulation();CHECK(lease.expired());
#ifdef _WIN32
            CHECK(!GetModuleHandleA(argv[1]));
#endif
            ++completed;
        }
        std::cout<<"AVR GPIO Core circuit: model="<<(u4?"atmega32u4":"atmega328p")<<" rate="<<rate<<" origin="<<origin
                 <<" epochs="<<completed<<" high=4.807692 low=0 padSnapshots=33,1,33 controls=descriptor,shared,rollback arena=absent leases=retired dll=unloaded\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
