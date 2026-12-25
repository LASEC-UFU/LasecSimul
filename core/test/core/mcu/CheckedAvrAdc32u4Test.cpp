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
using namespace lasecsimul;using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int main(int argc,char** argv){try{
    CHECK(argc==9);mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    const std::string rate=argv[4],step=argv[6];const uint64_t origin=std::stoull(argv[5]);const bool free=std::stoul(argv[7])!=0;
    const unsigned channel=std::stoul(argv[8]);CHECK(channel<14 && channel!=2 && channel!=3);
    const std::string input=channel<8?"PF"+std::to_string(channel):channel<11?"PD"+std::to_string(channel==8?4:channel==9?6:7):"PB"+std::to_string(channel-7);
    const unsigned bit=channel<8?channel:channel<11?(channel==8?4:channel==9?6:7):channel-7;
    CHECK(step=="before" || step=="after" || step=="none");const unsigned count=free?5:1;
    auto first=mcu::loadCheckedFirmwareFile(file);CHECK(first.model=="atmega32u4");auto adapter=mcu::lqemu::makeCheckedAvrGpioAdapter(first.descriptor);
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);components::FixedVolt* source=nullptr;
    session.components().registerFactory("avr",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("v",[&](const ComponentParams&){auto v=std::make_unique<components::FixedVolt>(Pin{"p"},5,true);source=v.get();return v;});
    for(const auto& [name,ohms]:{std::pair{"r100",100.0},std::pair{"r1k",1000.0}})
        session.components().registerFactory(name,[ohms](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},ohms);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto chip=session.addComponent("avr",{}),v=session.addComponent("v",{}),top=session.addComponent("r100",{}),bottom=session.addComponent("r1k",{}),out=session.addComponent("r1k",{}),g=session.addComponent("g",{});
    session.connectWire(v,"p",top,"p");session.connectWire(top,"n",chip,input);session.connectWire(chip,input,bottom,"p");session.connectWire(bottom,"n",g,"p");
    session.connectWire(chip,"PC6",out,"p");session.connectWire(out,"n",g,"p");CHECK(source);
    for(unsigned epoch=0;epoch<2;++epoch){
        auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& map:image.memory)if(map.base==0x800100){ram=static_cast<uint8_t*>(map.host);lease=map.owner;}CHECK(ram);ram[16]=0;ram[18]=255;
        for(unsigned n=32;n<42;++n)ram[n]=0;
        source->setVoltage(5);session.scheduler().markDirty(v);const uint64_t base=origin+epoch*12345;session.scheduler().runUntil(base);
        auto edge=[&](uint64_t cycle){return base+(cycle*125+1)/2;};unsigned observations=0;std::exception_ptr failure;
        if(step!="none")session.scheduler().scheduleAt(edge(step=="before"?1810:1812),[&]{source->setVoltage(2);session.scheduler().markDirty(v);});
        for(unsigned i=0;i<count;++i){const uint64_t due=3283+1664*i;
            session.scheduler().scheduleAt(edge(due+3)+1,[&,i]{try{CHECK(ram[16]==i);}catch(...){failure=std::current_exception();session.scheduler().pause();}});
            session.scheduler().scheduleAt(edge(due+40)+1,[&,i]{try{
                auto* component=session.mcuComponentForTesting(chip);CHECK(component->firmwareRunning() && component->health()==PluginHealthStatus::Ok);CHECK(ram[16]==i+1);
                const unsigned expected=step=="none" || (step=="after" && !i)?929:371;
                CHECK(unsigned(ram[32+2*i])+256u*ram[33+2*i]==expected && !(ram[18]&(1u<<bit)));
                // The Core's 10 MOhm GPIO input is in parallel with the 1 kohm bottom resistor.
                const auto actual=session.nodeVoltageOfPin(chip,input),wanted=(step=="none"?5.0:2.0)/(1.0+100.0*(1.0/1000+1.0/1e7));
                if(std::abs(actual-wanted)>=1e-5)throw std::runtime_error("ADC voltage: epoch="+std::to_string(epoch)+" actual="+std::to_string(actual)+" expected="+std::to_string(wanted));
                CHECK(std::abs(session.nodeVoltageOfPin(chip,"PC6")-((i&1)?0:5.0*1000/1040))<1e-5);++observations;
            }catch(...){failure=std::current_exception();session.scheduler().pause();}});
        }
        session.scheduler().scheduleAt(edge(3283+1664*(count-1)+64),[&]{session.scheduler().pause();});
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
    std::cout<<"AVR ADC32U4/Core: channel="<<channel<<" rate="<<rate<<" origin="<<origin<<" step="<<step<<" free="<<free<<" firstSample=1811 firstIRQ=3283 period=1664 epochs=2 IRQs="<<count<<" held=verified DIDR=verified GPIO=verified leases=retired dll=unloaded\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
