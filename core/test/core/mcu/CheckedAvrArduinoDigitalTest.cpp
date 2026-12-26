// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedAvrGpioAdapter.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/sources/FixedVolt.hpp"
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
using namespace lasecsimul;
using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int main(int argc,char** argv){try{
    CHECK(argc==9 || argc==10 || argc==11 || argc==12);const bool constructor=argc>=11;
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    const std::string rate=argv[4];std::string control=argc==(constructor?12:10)?argv[constructor?11:9]:"";
    const bool usbStartup=control.starts_with("usb-startup");
    if(usbStartup)control=control.size()>11?control.substr(12):"";
    const uint64_t origin=std::stoull(argv[5]);
    const auto inputAt=std::stoul(argv[6]),outputAt=std::stoul(argv[7]),resultsAt=std::stoul(argv[8]);
    const auto cookieAt=constructor?std::stoul(argv[9]):0,callsAt=constructor?std::stoul(argv[10]):0;
    auto first=mcu::loadCheckedFirmwareFile(file);const bool u4=first.model=="atmega32u4";
    CHECK(u4 || first.model=="atmega328p");auto adapter=mcu::lqemu::makeCheckedAvrGpioAdapter(first.descriptor);
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    session.components().registerFactory("avr",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("v",[](const ComponentParams&){return std::make_unique<components::FixedVolt>(Pin{"p"},5.0,true);});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto chip=session.addComponent("avr",{}),v=session.addComponent("v",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
    if(control!="disconnected")session.connectWire(chip,u4?"PE6":"PD7",v,"p");
    session.connectWire(chip,control=="wrong-output"?(u4?"PB5":"PB1"):(u4?"PB4":"PB0"),r,"p");session.connectWire(r,"n",g,"p");
    for(unsigned epoch=0;epoch<2;++epoch){
        CHECK(!session.setProperty(v,"voltage",PropertyValue{epoch?0.0:5.0}));
        auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);uint8_t* ram=nullptr;uint32_t size=0;std::weak_ptr<void> lease;
        for(const auto& map:image.memory)if(map.base==0x800100){ram=static_cast<uint8_t*>(map.host);size=map.size;lease=map.owner;}CHECK(ram);
        for(auto address:{inputAt,outputAt,resultsAt,resultsAt+1})CHECK(address>=0x800100 && address<0x800100+size);
        ram[inputAt-0x800100]=7;ram[outputAt-0x800100]=8;ram[resultsAt-0x800100]=ram[resultsAt+1-0x800100]=0xa5;
        if(constructor){
            CHECK(cookieAt>=0x800100 && cookieAt<0x800100+size && callsAt>=0x800100 && callsAt<0x800100+size);
            ram[cookieAt-0x800100]=ram[callsAt-0x800100]=0xa5;
        }
        const auto base=origin+epoch*12345;session.scheduler().runUntil(base);unsigned observations=0;std::exception_ptr failure;
        const uint64_t firstObservation=usbStartup?10000000:30000;
        for(unsigned i=0;i<2;++i)session.scheduler().scheduleAt(base+firstObservation+20000*i,[&]{try{
            auto* component=session.mcuComponentForTesting(chip);
            if(!component->firmwareRunning() || component->health()!=PluginHealthStatus::Ok)throw std::runtime_error(component->qemuLogs());
            CHECK(ram[resultsAt-0x800100]==(epoch?0:1) && ram[resultsAt+1-0x800100]==(epoch?0:1));
            CHECK(ram[inputAt-0x800100]==7 && ram[outputAt-0x800100]==8);
            if(constructor)CHECK(ram[cookieAt-0x800100]==0x6d && ram[callsAt-0x800100]==2);
            const double voltage=epoch?0:5.0*1000/1040;
            CHECK(std::abs(session.nodeVoltageOfPin(r,"p")-voltage)<1e-5);++observations;
        }catch(...){failure=std::current_exception();session.scheduler().pause();}});
        session.scheduler().scheduleAt(base+firstObservation+25000,[&]{session.scheduler().pause();});
        if(rate=="switch"){
            session.scheduler().scheduleAt(base+1000,[&]{session.scheduler().setRealTimeRate(3);});
            session.scheduler().scheduleAt(base+5000,[&]{session.scheduler().setRealTimeRate(0);});
        }
        session.scheduler().setRealTimeRate(rate=="switch"?1:std::stod(rate));session.scheduler().pause();session.scheduler().start();
        session.loadCheckedMcuFirmware(chip,std::move(image));session.scheduler().resume();const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<until);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        if(failure){session.stopSimulation();std::rethrow_exception(failure);}CHECK(observations==2);
        session.stopSimulation();CHECK(lease.expired());
#ifdef _WIN32
        CHECK(!GetModuleHandleA(argv[1]));
#endif
    }
    std::cout<<"AVR Arduino digital/Core: model="<<(u4?"atmega32u4":"atmega328p")<<" rate="<<rate<<" origin="<<origin
             <<" epochs=2 SDK=digitalAPI entry="<<((control=="framework" || usbStartup)?"sdkMain":"own")<<" inputPin=7 outputPin=8 samples=1,1;0,0 GPIO=4.807692,0 leases=retired dll=unloaded"
             <<(constructor?" constructor=109 indirectCalls=2":"")<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
