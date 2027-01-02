// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32RccAdapter.hpp"
#include "mcu/lqemu/CheckedStm32ClockAdapter.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "mcu/lqemu/CheckedSubwordModule.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include "lqemu/chip.h"
#include <chrono>
#include <cstring>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==6 || argc==7);const bool previewOnly=argc==7 && std::wcscmp(argv[6],L"preview-only")==0;const bool badClock=argc==7 && !previewOnly;const uint64_t hz=std::stoull(argv[5]);CHECK(hz==16000000);
        mcu::CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];
        auto image=mcu::loadCheckedFirmwareFile(options);auto adapter=previewOnly?mcu::lqemu::makeCheckedStm32ClockAdapter(image.descriptor):mcu::lqemu::makeCheckedStm32RccAdapter(image.descriptor);if(!previewOnly)CHECK(adapter->memoryRegions().size()==12 && adapter->pinMap().size()==51);
        LqChipView view{};CHECK(lq_chip_open(&view,image.descriptor.data(),image.descriptor.size()));
        auto altered=image.descriptor;const auto* cpu=lq_chip_record(&view,LQ_CHIP_CPU,0);const size_t hzAt=static_cast<size_t>(cpu-view.image)+8;
        const uint32_t otherHz=168000000;for(unsigned i=0;i<4;++i)altered.at(hzAt+i)=static_cast<uint8_t>(otherHz>>(i*8));
        bool refused=false;try{(previewOnly?mcu::lqemu::makeCheckedStm32ClockAdapter(altered):mcu::lqemu::makeCheckedStm32RccAdapter(altered));}catch(const std::runtime_error&){refused=true;}CHECK(refused);
        auto probe=previewOnly?mcu::lqemu::makeCheckedStm32ClockAdapter(image.descriptor):mcu::lqemu::makeCheckedStm32RccAdapter(image.descriptor);auto modules=probe->createModules();
        if(previewOnly){unsigned verifiedWidths=0;for(auto& module:modules){auto* subword=dynamic_cast<mcu::lqemu::CheckedSubwordModule*>(module.get());auto* timed=dynamic_cast<mcu::lqemu::CheckedTimedModule*>(module.get());if(!subword || !timed)continue;for(const unsigned size:{1,2,4}){const auto preview=subword->previewCheckedReadWidth(module->memStart(),size,100);if(!preview)continue;const auto repeated=subword->previewCheckedReadWidth(module->memStart(),size,200);CHECK(repeated && *repeated==*preview);CHECK(subword->readCheckedWidth(module->memStart(),size,100)==*preview);if(size==4)CHECK(module->readRegister(module->memStart())==*preview);++verifiedWidths;}}CHECK(verifiedWidths>=5);std::cout<<"Checked STM32 MMIO preview: widths="<<verifiedWidths<<" pure=verified replay=stable\n";return 0;}
        auto* b=modules[1].get();auto* sys=modules[9].get();auto* exti=modules[10].get();auto* rcc=modules[11].get();
        auto* irqs=dynamic_cast<mcu::lqemu::CheckedIrqSource*>(probe.get());CHECK(irqs);
        sys->writeRegister(sys->memStart()+8,0x10);CHECK(sys->readRegister(sys->memStart()+8)==0);
        rcc->writeRegister(rcc->memStart()+0x44,0x4000);sys->writeRegister(sys->memStart()+8,0x10);CHECK(sys->readRegister(sys->memStart()+8)==0x10);
        exti->writeRegister(exti->memStart(),2);exti->writeRegister(exti->memStart()+8,2);b->setInputLevel(1,true);
        auto changes=irqs->sampleCheckedIrqs(0);CHECK(changes.size()==1 && changes[0].line==7 && changes[0].level);
        rcc->writeRegister(rcc->memStart()+0x24,0x4000);CHECK(exti->readRegister(exti->memStart()+20)==2);
        sys->writeRegister(sys->memStart()+8,0x10);CHECK(sys->readRegister(sys->memStart()+8)==0 && irqs->sampleCheckedIrqs(1).empty());
        rcc->writeRegister(rcc->memStart()+0x24,0);CHECK(sys->readRegister(sys->memStart()+8)==0);
        exti->writeRegister(exti->memStart()+20,2);changes=irqs->sampleCheckedIrqs(2);CHECK(changes.size()==1 && !changes[0].level);
        uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);lease=m.owner;}CHECK(ram);
        auto word=[&](unsigned at){uint32_t v;std::memcpy(&v,ram+at,4);return v;};
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
        session.components().registerFactory("stm32-rcc",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
        session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
        session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
        const auto chip=session.addComponent("stm32-rcc",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
        session.connectWire(chip,"PA0",r,"p");session.connectWire(r,"n",g,"p");auto* component=session.mcuComponentForTesting(chip);
        auto edge=[&](uint64_t cycles){return (cycles*1000000000+hz-1)/hz;};unsigned observed=0;
        if(!badClock){
            for(const uint64_t cycle:{9,13,19,21,28})session.scheduler().scheduleAt(edge(cycle)+1,[&,cycle]{const double voltage=session.nodeVoltageOfPin(chip,"PA0");CHECK(cycle==19 || cycle==21?voltage<0.1:voltage>3.0);++observed;});
            session.scheduler().scheduleAt(edge(40),[&]{session.scheduler().pause();});
        }
        session.scheduler().setRealTimeRate(std::stod(argv[4]));session.scheduler().pause();session.scheduler().start();
        session.loadCheckedMcuFirmware(chip,std::move(image));session.scheduler().resume();const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
        if(badClock){
            while(component->firmwareRunning()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
            session.scheduler().submitOwnerTask([&]{CHECK(component->health()==PluginHealthStatus::Faulted && component->qemuLogs().find("unsupported checked RCC clock/peripheral change")!=std::string::npos);}).get();
            session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked STM32 RCC: unsupportedClock=refused health=faulted leases=retired\n";return 0;
        }
        while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        session.scheduler().submitOwnerTask([&]{CHECK(observed==5 && word(0)==0 && word(4)==0 && word(8)==1);CHECK(component->firmwareRunning() && !component->arenaBridge().isOpen());}).get();
        session.stopSimulation();CHECK(lease.expired());
        std::cout<<"Checked STM32 RCC: hz="<<hz<<" high="<<edge(9)<<" gatedWrite="<<edge(13)<<" reset="<<edge(19)<<" held="<<edge(21)<<" restored="<<edge(28)<<" syscfg=reset-only exti=pending-preserved gatedRead=0 heldRead=0 odr=1 arena=absent leases=retired\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
