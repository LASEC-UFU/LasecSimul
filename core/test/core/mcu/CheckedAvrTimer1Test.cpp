// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedAvrGpioAdapter.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
using namespace lasecsimul;using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int main(int argc,char** argv){try{
    CHECK(argc==8 || argc==9);const unsigned unit=argc==9?std::stoul(argv[8]):1;CHECK(unit==1 || unit==2 || unit==3);
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    const std::string rate=argv[4];const uint64_t origin=std::stoull(argv[5]);const unsigned mode=std::stoul(argv[6]),firstFlag=std::stoul(argv[7]);
    CHECK(mode==0 || mode==1 || mode==(unit==2?2u:4u));
    const unsigned period=unit==2?(mode==0?8192:mode==1?16320:1152):(mode==0?524288:mode==1?4080:2336),count=unit==2?5:mode==0?1:5;
    auto first=mcu::loadCheckedFirmwareFile(file);auto adapter=mcu::lqemu::makeCheckedAvrGpioAdapter(first.descriptor);
    CHECK(unit!=3 || first.model=="atmega32u4");
    CHECK(unit!=2 || first.model=="atmega328p");
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    session.components().registerFactory("avr",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto chip=session.addComponent("avr",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
    session.connectWire(chip,"PB5",r,"p");session.connectWire(r,"n",g,"p");
    for(unsigned epoch=0;epoch<2;++epoch){
        auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& map:image.memory)if(map.base==0x800100){ram=static_cast<uint8_t*>(map.host);lease=map.owner;}CHECK(ram);ram[16]=ram[17]=ram[18]=0;
        const auto base=origin+epoch*12345;session.scheduler().runUntil(base);unsigned observations=0;std::exception_ptr failure;
        auto edge=[&](uint64_t cycle){return base+(cycle*125+1)/2;};
        for(unsigned i=0;i<count;++i){
            const auto due=firstFlag+period*i;
            session.scheduler().scheduleAt(edge(due+3)+1,[&,i]{try{CHECK(ram[16]==i);}catch(...){failure=std::current_exception();session.scheduler().pause();}});
            session.scheduler().scheduleAt(edge(due+32)+1,[&,i]{try{
                auto* component=session.mcuComponentForTesting(chip);CHECK(component->firmwareRunning() && component->health()==PluginHealthStatus::Ok);
                CHECK(ram[16]==i+1);
                if(mode==4 || (unit==2 && mode==2))CHECK(ram[17]==(unit==2?0:1) && !ram[18]);
                CHECK(std::abs(session.nodeVoltageOfPin(chip,"PB5")-((i&1)?0:5.0*1000/1040))<1e-5);++observations;
            }catch(...){failure=std::current_exception();session.scheduler().pause();}});
        }
        session.scheduler().scheduleAt(edge(firstFlag+period*(count-1)+64),[&]{session.scheduler().pause();});
        if(rate=="switch"){
            session.scheduler().scheduleAt(base+1000,[&]{session.scheduler().setRealTimeRate(3);});
            session.scheduler().scheduleAt(base+5000,[&]{session.scheduler().setRealTimeRate(0);});
        }
        session.scheduler().setRealTimeRate(rate=="switch"?1:std::stod(rate));session.scheduler().pause();session.scheduler().start();
        session.loadCheckedMcuFirmware(chip,std::move(image));session.scheduler().resume();const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<until);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        if(failure){session.stopSimulation();std::rethrow_exception(failure);}CHECK(observations==count);session.stopSimulation();CHECK(lease.expired());
#ifdef _WIN32
        CHECK(!GetModuleHandleA(argv[1]));
#endif
    }
    std::cout<<"AVR Timer"<<unit<<"/Core: mode="<<mode<<" rate="<<rate<<" origin="<<origin<<" firstFlag="<<firstFlag<<" period="<<period
             <<" epochs=2 IRQs="<<count<<" counterBits="<<(unit==2?8:16)<<" GPIO=verified leases=retired dll=unloaded\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
