// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32RccAdapter.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/sources/FixedVolt.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include "lqemu/chip.h"
#include "lqemu/chip_cpu.h"
#include <cstring>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==6);const bool service=std::wstring(argv[5])==L"service";
        CHECK(service || std::wstring(argv[5])==L"exclusive");
        mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
        auto image=mcu::loadCheckedFirmwareFile(file);LqChipCpuConfig cpu{};
        CHECK(lq_chip_cpu_config(image.descriptor.data(),image.descriptor.size(),&cpu));
        CHECK(cpu.external_irqs==86 && cpu.priority_bits==4 && cpu.reset_hz==16000000);
        LqChipView view{};CHECK(lq_chip_open(&view,image.descriptor.data(),image.descriptor.size()));
        CHECK(lq_chip_count(&view,LQ_CHIP_MEMORY)==3);
        auto adapter=mcu::lqemu::makeCheckedStm32RccAdapter(image.descriptor);
        CHECK(std::string(adapter->chipId())=="stm32f411ce" && adapter->pinMap().size()==36);
        for(const auto& pin:adapter->pinMap())CHECK(pin.pinId!="PB11" && pin.pinId!="PD2" && pin.pinId!="PC0");
        uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& map:image.memory)if(map.base==0x20000000){CHECK(map.size==0x20000);ram=static_cast<uint8_t*>(map.host);lease=map.owner;}
        CHECK(ram);auto word=[&](unsigned at){uint32_t value;std::memcpy(&value,ram+at,4);return value;};
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);components::FixedVolt* source=nullptr;
        session.components().registerFactory("f411",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
        session.components().registerFactory("v",[&](const ComponentParams&){auto v=std::make_unique<components::FixedVolt>(Pin{"p"},0,true);source=v.get();return v;});
        session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
        session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
        const auto chip=session.addComponent("f411",{}),v=session.addComponent("v",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
        session.connectWire(chip,"PA0",v,"p");session.connectWire(chip,"PC13",r,"p");session.connectWire(r,"n",g,"p");
        unsigned observed=0;std::exception_ptr failure;
        auto at=[&](uint64_t when,std::function<void()> action){session.scheduler().scheduleAt(when,[&,action]{try{action();}catch(...){failure=std::current_exception();session.scheduler().pause();}});};
        at(5000,[&]{source->setVoltage(3.3);source->setVoltage(0);session.scheduler().markDirty(v);});
        at(9000,[&]{CHECK(word(0)==0 && word(12)==0x411ce);++observed;});
        at(10000,[&]{source->setVoltage(3.3);session.scheduler().markDirty(v);});
        at(15000,[&]{CHECK(word(0)==1 && word(4)==22 && word(8)==1);CHECK(session.nodeVoltageOfPin(chip,"PC13")>3.0);++observed;});
        at(20000,[&]{source->setVoltage(0);session.scheduler().markDirty(v);});
        at(25000,[&]{CHECK(word(0)==2 && word(4)==22 && word(8)==0);CHECK(session.nodeVoltageOfPin(chip,"PC13")<0.1);++observed;});
        at(30000,[&]{session.scheduler().pause();});
        session.scheduler().setRealTimeRate(std::stod(argv[4]));session.scheduler().pause();session.scheduler().start();
        if(service){auto ids=session.loadCheckedMcuFirmwareGroup({{chip,std::move(image)}});CHECK(ids.size()==1 && ids[0].launchGeneration);}
        else {auto id=session.loadCheckedMcuFirmware(chip,std::move(image));CHECK(id.launchGeneration);}
        session.scheduler().resume();const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
        while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        if(failure){session.stopSimulation();std::rethrow_exception(failure);}
        session.scheduler().submitOwnerTask([&]{CHECK(observed==3);CHECK(session.mcuComponentForTesting(chip)->firmwareRunning());CHECK(!session.mcuComponentForTesting(chip)->arenaBridge().isOpen());}).get();
        session.stopSimulation();CHECK(lease.expired());
        std::cout<<"F411 finite slice: mode="<<(service?"service":"exclusive")<<" flash=524288 ram=131072 stack=top irqSlots=86 priorityBits=4 pads=36 rccGates=1 exti0=2 pc13=high,low observations=3 arena=absent leases=retired\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
