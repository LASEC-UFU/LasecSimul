// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32GpioAdapter.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/sources/FixedVolt.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include "lqemu/chip.h"
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int wmain(int argc,wchar_t** argv) {
    try {
        CHECK(argc==6 || argc==8);const uint64_t hz=std::stoull(argv[5]);
        mcu::CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];
        auto image=mcu::loadCheckedFirmwareFile(options);
        auto adapter=mcu::lqemu::makeCheckedStm32GpioAdapter(image.descriptor);
        const auto ports=adapter->memoryRegions().size(),pins=adapter->pinMap().size();
        CHECK(ports==(argc==8?std::stoul(argv[6]):9u) && pins==(argc==8?std::stoul(argv[7]):51u));
        unsigned invalid=0;
        auto reject=[&](std::vector<uint8_t> data){bool rejected=false;
            try{mcu::lqemu::makeCheckedStm32GpioAdapter(data);}catch(const std::runtime_error&){rejected=true;}CHECK(rejected);++invalid;};
        LqChipView view{};CHECK(lq_chip_open(&view,image.descriptor.data(),image.descriptor.size()));
        auto replace=[&](const uint8_t* record,unsigned word,uint32_t value){auto data=image.descriptor;
            const size_t at=static_cast<size_t>(record-view.image)+word*4;for(unsigned i=0;i<4;++i)data.at(at+i)=static_cast<uint8_t>(value>>(i*8));return data;};
        auto corrupt=image.descriptor;corrupt[0]=0;reject(std::move(corrupt));
        const uint8_t* firstPort=nullptr;
        for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
            if(std::string_view(lq_chip_string(&view,lq_chip_word(r,0)))=="GPIOA"){firstPort=r;break;}}
        CHECK(firstPort);reject(replace(firstPort,2,lq_chip_word(firstPort,0)));reject(replace(firstPort,4,4));
        const uint32_t portIndex=static_cast<uint32_t>((firstPort-lq_chip_record(&view,LQ_CHIP_PERIPHERAL,0))/view.sections[LQ_CHIP_PERIPHERAL-1].stride);
        for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PARAMETER);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_PARAMETER,i);
            if(lq_chip_word(r,0)==portIndex && std::string_view(lq_chip_string(&view,lq_chip_word(r,1)))=="port"){
                reject(replace(r,2,9));reject(replace(r,2,1));reject(replace(r,1,lq_chip_word(firstPort,0)));break;}}
        CHECK(invalid==6);
        // Descriptor data is copied, not retained through a dangling view.
        auto copied=image.descriptor;auto independent=mcu::lqemu::makeCheckedStm32GpioAdapter(copied);copied.clear();
        auto modules=independent->createModules();CHECK(modules.size()==ports);
        CHECK(modules[0]->readRegister(modules[0]->memStart())==0xa8000000);
        CHECK(modules[1]->readRegister(modules[1]->memStart()+8)==0xc0);
        bool refused=false;try{adapter->buildLaunchArgs("ignored");}catch(const std::exception&){refused=true;}CHECK(refused);
        uint8_t* ram=nullptr;std::shared_ptr<void> memory;
        for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);memory=m.owner;}
        CHECK(ram);std::weak_ptr<void> lease=memory;memory.reset();
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
        session.components().registerFactory("stm32-gpio",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
        session.components().registerFactory("v",[](const ComponentParams&){return std::make_unique<components::FixedVolt>(Pin{"p"},3.3,true);});
        session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
        session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
        const auto chip=session.addComponent("stm32-gpio",{}),v=session.addComponent("v",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
        session.connectWire(chip,"PA1",v,"p");session.connectWire(chip,"PA0",r,"p");session.connectWire(r,"n",g,"p");
        auto edge=[&](uint64_t cycle){return (cycle*1000000000+hz-1)/hz;};
        std::vector<unsigned> observed;
        for(const uint64_t cycle:{4,9,11})session.scheduler().scheduleAt(edge(cycle)+1,[&,cycle]{
            const double voltage=session.nodeVoltageOfPin(chip,"PA0");
            CHECK(cycle==9?voltage<0.1:voltage>3.0);observed.push_back(static_cast<unsigned>(cycle));
        });
        session.scheduler().scheduleAt(edge(20),[&]{session.scheduler().pause();});
        session.scheduler().setRealTimeRate(std::stod(argv[4]));session.scheduler().pause();session.scheduler().start();
        const auto identity=session.loadCheckedMcuFirmware(chip,std::move(image));CHECK(identity.launchGeneration);
        session.scheduler().resume();const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
        while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        session.scheduler().submitOwnerTask([&]{
            CHECK((observed==std::vector<unsigned>{4,9,11}));uint32_t value;std::memcpy(&value,ram,4);CHECK((value&3)==3);
            auto* component=session.mcuComponentForTesting(chip);CHECK(component->firmwareRunning() && !component->arenaBridge().isOpen());
        }).get();
        session.stopSimulation();CHECK(lease.expired());
        std::cout<<"Checked STM32 GPIO: ports="<<ports<<" pins="<<pins<<" hz="<<hz<<" high="<<edge(4)<<" low="<<edge(9)<<" setWins="<<edge(11)<<" idr01=3 invalid=6 circuit=1 arena=absent leases=retired\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
