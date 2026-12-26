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
    CHECK(argc==8);mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    const std::string rate=argv[4];const uint64_t origin=std::stoull(argv[5]);const uint32_t results=std::stoul(argv[6]),count=std::stoul(argv[7]);
    CHECK(results>=0x800100 && results<=0x8008f8 && count>=0x800100 && count<0x800900);
    const std::array<unsigned,8> codes{0,255,85,166,10,13,127,128};
    auto first=mcu::loadCheckedFirmwareFile(file);CHECK(first.model=="atmega328p" || first.model=="atmega32u4");const bool u4=first.model=="atmega32u4";
    const char* tx=u4?"PD3":"PD1";const char* rx=u4?"PD2":"PD0";auto adapter=mcu::lqemu::makeCheckedAvrGpioAdapter(first.descriptor);
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    session.components().registerFactory("avr",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    const auto chip=session.addComponent("avr",{});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto r=session.addComponent("r",{}),g=session.addComponent("g",{});
    session.connectWire(chip,tx,chip,rx);session.connectWire(chip,tx,r,"p");session.connectWire(r,"n",g,"p");
    for(unsigned epoch=0;epoch<2;++epoch){
        auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& map:image.memory)if(map.base==0x800100){ram=static_cast<uint8_t*>(map.host);lease=map.owner;}CHECK(ram);
        ram[count-0x800100]=255;for(unsigned i=0;i<8;++i)ram[results-0x800100+i]=0xcc;
        const uint64_t base=origin+epoch*12345;session.scheduler().runUntil(base);bool observed=false;std::exception_ptr failure;
        // The preserved Uno diagnostic completes all eight bytes at cycle
        // 8104. Observe at cycle 16000, retaining margin and identical checks.
        session.scheduler().scheduleAt(base+1000001,[&]{try{
            auto* component=session.mcuComponentForTesting(chip);CHECK(component->firmwareRunning() && component->health()==PluginHealthStatus::Ok);
            CHECK(ram[count-0x800100]==8);
            for(unsigned i=0;i<8;++i)CHECK(ram[results-0x800100+i]==codes[i]);
            const auto properties=component->propertyDescriptors();auto get=[&](const char* name){for(const auto& p:properties)if(p.name==name)return p.get();throw std::runtime_error("missing monitor property");};
            CHECK(std::get<std::string>(get(u4?"uart1_tx_monitor_hex":"uart0_tx_monitor_hex"))=="00ff55a60a0d7f80" && std::get<std::string>(get(u4?"uart1_rx_monitor_hex":"uart0_rx_monitor_hex"))=="00ff55a60a0d7f80");
            CHECK(std::abs(session.nodeVoltageOfPin(chip,tx)-5/(1+40*(1.0/1000+1.0/1e7)))<1e-5);
            observed=true;
        }catch(...){failure=std::current_exception();}session.scheduler().pause();});
        if(rate=="switch"){
            session.scheduler().scheduleAt(base+1000,[&]{session.scheduler().setRealTimeRate(3);});
            session.scheduler().scheduleAt(base+5000,[&]{session.scheduler().setRealTimeRate(0);});
        }
        session.scheduler().setRealTimeRate(rate=="switch"?1:std::stod(rate));session.scheduler().pause();session.scheduler().start();
        session.loadCheckedMcuFirmware(chip,std::move(image));session.scheduler().resume();const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<until);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        session.stopSimulation();if(failure)std::rethrow_exception(failure);CHECK(observed && lease.expired());
#ifdef _WIN32
        CHECK(!GetModuleHandleA(argv[1]));
#endif
    }
    std::cout<<"AVR HardwareSerial/Core: rate="<<rate<<" origin="<<origin<<" epochs=2 bytes=8 payload=00ff55a60a0d7f80 format=8E2 originalSDK=1.8.8 entry=own leases=retired dll=unloaded\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
