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
using namespace lasecsimul;
using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int main(int argc,char** argv){try{
    CHECK(argc==7);mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    const std::string rate=argv[4];const uint64_t origin=std::stoull(argv[5]),resultsAt=std::stoull(argv[6]);
    auto first=mcu::loadCheckedFirmwareFile(file);auto adapter=mcu::lqemu::makeCheckedAvrGpioAdapter(first.descriptor);
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    session.components().registerFactory("avr",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto chip=session.addComponent("avr",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
    session.connectWire(chip,"PB5",r,"p");session.connectWire(r,"n",g,"p");
    for(unsigned epoch=0;epoch<2;++epoch){
        auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);uint8_t* ram=nullptr;uint32_t size=0;std::weak_ptr<void> lease;
        for(const auto& m:image.memory)if(m.base==0x800100){ram=static_cast<uint8_t*>(m.host);size=m.size;lease=m.owner;}CHECK(ram);
        CHECK(resultsAt>=0x800100 && resultsAt+7<=0x800100+size);ram[16]=uint8_t(2*epoch);
        const unsigned a=0xa5^(2*epoch),b=0x3c;
        const std::array<uint8_t,7> expected{uint8_t(a&b),uint8_t(a|b),uint8_t(a^b),uint8_t(a&0x5a),uint8_t(a|0xa5),uint8_t(255-a),uint8_t((a%16)*16+a/16)};
        const auto base=origin+epoch*12345;session.scheduler().runUntil(base);unsigned observations=0;std::exception_ptr failure;
        for(unsigned i=0;i<2;++i)session.scheduler().scheduleAt(base+20000+20000*i,[&]{try{
            auto* component=session.mcuComponentForTesting(chip);CHECK(component->firmwareRunning() && component->health()==PluginHealthStatus::Ok);
            const auto offset=resultsAt-0x800100;for(unsigned j=0;j<7;++j)CHECK(ram[offset+j]==expected[j]);
            CHECK(ram[16]==2*epoch && ram[0]==0xa5 && ram[1]==0x3c);
            const double voltage=epoch?0:5.0*1000/1040;CHECK(std::abs(session.nodeVoltageOfPin(chip,"PB5")-voltage)<1e-5);
            ++observations;
        }catch(...){failure=std::current_exception();session.scheduler().pause();}});
        session.scheduler().scheduleAt(base+45000,[&]{session.scheduler().pause();});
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
    std::cout<<"AVR logic C/Core: rate="<<rate<<" origin="<<origin<<" epochs=2 byteResults=7 GPIO=4.807692,0 leases=retired\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
