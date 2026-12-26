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
    CHECK(argc==6);mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    const std::string rate=argv[4];const uint64_t origin=std::stoull(argv[5]);
    auto first=mcu::loadCheckedFirmwareFile(file);CHECK(first.model=="atmega328p" || first.model=="atmega32u4");const bool u4=first.model=="atmega32u4";
    const char* tx=u4?"PD3":"PD1";const char* rx=u4?"PD2":"PD0";auto adapter=mcu::lqemu::makeCheckedAvrGpioAdapter(first.descriptor);
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    session.components().registerFactory("avr",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto chip=session.addComponent("avr",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
    session.connectWire(chip,tx,chip,rx);session.connectWire(chip,tx,r,"p");session.connectWire(r,"n",g,"p");
    for(unsigned epoch=0;epoch<2;++epoch){
        auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& map:image.memory)if(map.base==0x800100){ram=static_cast<uint8_t*>(map.host);lease=map.owner;}CHECK(ram);for(unsigned i=16;i<34;++i)ram[i]=0;
        const uint64_t base=origin+epoch*12345;session.scheduler().runUntil(base);auto edge=[&](uint64_t c){return base+(c*125+1)/2;};unsigned observed=0;std::exception_ptr failure;
        auto at=[&](uint64_t cycle,bool high){session.scheduler().scheduleAt(edge(cycle)+1,[&,high]{try{
            const auto actual=session.nodeVoltageOfPin(chip,tx),want=high?5/(1+40*(1.0/1000+1.0/1e7)):0;
            if(std::abs(actual-want)>=1e-5)throw std::runtime_error("UART voltage expected="+std::to_string(want)+" actual="+std::to_string(actual));++observed;
        }catch(...){failure=std::current_exception();session.scheduler().pause();}});};
        for(unsigned frame=0;frame<2;++frame){const unsigned word=frame?0xa6:0x55;
            for(unsigned slot=0;slot<10;++slot){const bool high=slot==9 || (slot && ((word>>(slot-1))&1));at(31+640*frame+64*slot,high);}
        }
        at(1311,true);bool completed=false;
        session.scheduler().scheduleAt(edge(2000)+1,[&]{try{
            auto* component=session.mcuComponentForTesting(chip);CHECK(component->firmwareRunning() && component->health()==PluginHealthStatus::Ok);
            CHECK(ram[16]==2 && ram[18]==1 && ram[19]==2 && ram[32]==0x55 && ram[33]==0xa6);
            const auto properties=component->propertyDescriptors();auto get=[&](const char* name){for(const auto& p:properties)if(p.name==name)return p.get();throw std::runtime_error("missing monitor property");};
            CHECK(std::get<std::string>(get(u4?"uart1_tx_monitor_hex":"uart0_tx_monitor_hex"))=="55a6" && std::get<std::string>(get(u4?"uart1_rx_monitor_hex":"uart0_rx_monitor_hex"))=="55a6");completed=true;
        }catch(...){failure=std::current_exception();}session.scheduler().pause();});
        if(rate=="switch"){
            session.scheduler().scheduleAt(base+1000,[&]{session.scheduler().setRealTimeRate(3);});session.scheduler().scheduleAt(base+5000,[&]{session.scheduler().setRealTimeRate(0);});
        }
        session.scheduler().setRealTimeRate(rate=="switch"?1:std::stod(rate));session.scheduler().pause();session.scheduler().start();session.loadCheckedMcuFirmware(chip,std::move(image));session.scheduler().resume();
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(30);while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<until);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        session.stopSimulation();if(failure)std::rethrow_exception(failure);CHECK(completed && observed==21 && lease.expired());
#ifdef _WIN32
        CHECK(!GetModuleHandleA(argv[1]));
#endif
    }
    std::cout<<"AVR USART/Core: firstTX=31 bit=64 end=1311 RX=55a6 IRQs=RX/UDRE/TX rate="<<rate<<" origin="<<origin<<" epochs=2 monitor=55a6 leases=retired dll=unloaded\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
