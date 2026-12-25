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
    CHECK(argc==7);mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    const std::string rate=argv[4];const uint64_t origin=std::stoull(argv[5]);const unsigned profile=std::stoul(argv[6]);CHECK(profile<4);
    const unsigned firsts[]={32813,16557,32813,19309},words[]={0,258,510,301},masks[]={4,64,128,32};const unsigned firstFlag=firsts[profile],period=profile==2?65408:32768;
    auto first=mcu::loadCheckedFirmwareFile(file);CHECK(first.model=="atmega32u4");auto adapter=mcu::lqemu::makeCheckedAvrGpioAdapter(first.descriptor);
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    session.components().registerFactory("avr",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto chip=session.addComponent("avr",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});session.connectWire(chip,"PB5",r,"p");session.connectWire(r,"n",g,"p");
    for(unsigned epoch=0;epoch<2;++epoch){
        auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& map:image.memory)if(map.base==0x800100){ram=static_cast<uint8_t*>(map.host);lease=map.owner;}CHECK(ram);for(unsigned i=16;i<42;++i)ram[i]=0;
        const uint64_t base=origin+epoch*12345;session.scheduler().runUntil(base);auto edge=[&](uint64_t c){return base+(c*125+1)/2;};unsigned observed=0;std::exception_ptr failure;
        for(unsigned i=0;i<5;++i){const uint64_t due=firstFlag+(uint64_t)period*i;
            session.scheduler().scheduleAt(edge(due+3)+1,[&,i]{try{CHECK(ram[16]==i);}catch(...){failure=std::current_exception();session.scheduler().pause();}});
            session.scheduler().scheduleAt(edge(due+40)+1,[&,i]{try{
                auto* component=session.mcuComponentForTesting(chip);CHECK(component->firmwareRunning() && component->health()==PluginHealthStatus::Ok);CHECK(ram[16]==i+1);
                const unsigned value=ram[32+2*i]+256u*ram[33+2*i];if(value!=words[profile])throw std::runtime_error("Timer4 word expected="+std::to_string(words[profile])+" actual="+std::to_string(value));
                CHECK(!(ram[18]&masks[profile]));CHECK(std::abs(session.nodeVoltageOfPin(chip,"PB5")-((i&1)?0:5.0*1000/1040))<1e-5);++observed;
            }catch(...){failure=std::current_exception();session.scheduler().pause();}});
        }
        session.scheduler().scheduleAt(edge(firstFlag+(uint64_t)period*4+64),[&]{session.scheduler().pause();});
        if(rate=="switch"){
            session.scheduler().scheduleAt(base+1000,[&]{session.scheduler().setRealTimeRate(3);});session.scheduler().scheduleAt(base+5000,[&]{session.scheduler().setRealTimeRate(0);});
        }
        session.scheduler().setRealTimeRate(rate=="switch"?1:std::stod(rate));session.scheduler().pause();session.scheduler().start();session.loadCheckedMcuFirmware(chip,std::move(image));session.scheduler().resume();
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(30);while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<until);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        session.stopSimulation();if(failure)std::rethrow_exception(failure);CHECK(observed==5 && lease.expired());
#ifdef _WIN32
        CHECK(!GetModuleHandleA(argv[1]));
#endif
    }
    std::cout<<"AVR Timer4/Core: profile="<<profile<<" rate="<<rate<<" origin="<<origin<<" firstFlag="<<firstFlag<<" period="<<period<<" word="<<words[profile]<<" IRQs=5 epochs=2 GPIO=loaded leases=retired dll=unloaded\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
