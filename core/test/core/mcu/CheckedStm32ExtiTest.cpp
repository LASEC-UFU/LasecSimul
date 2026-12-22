// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32GpioAdapter.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/sources/FixedVolt.hpp"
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
        CHECK(argc==6 || argc==8);const uint64_t hz=std::stoull(argv[5]);
        mcu::CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];
        auto image=mcu::loadCheckedFirmwareFile(options);
        auto adapter=mcu::lqemu::makeCheckedStm32ExtiAdapter(image.descriptor);CHECK(adapter->memoryRegions().size()==(argc==8?std::stoul(argv[6]):9u)+2 && adapter->pinMap().size()==(argc==8?std::stoul(argv[7]):51u));
        LqChipView view{};CHECK(lq_chip_open(&view,image.descriptor.data(),image.descriptor.size()));
        const uint8_t* extiRecord=nullptr;uint32_t extiIndex=0,gpioName=0;
        for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
            const std::string_view name=lq_chip_string(&view,lq_chip_word(r,0));if(name=="EXTI"){extiRecord=r;extiIndex=i;}if(name=="GPIOA")gpioName=lq_chip_word(r,0);}
        CHECK(extiRecord && gpioName);const uint8_t* first=nullptr;const uint8_t* second=nullptr;
        for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_IRQ);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_IRQ,i);if(lq_chip_word(r,0)==extiIndex){if(!first)first=r;else if(!second)second=r;}}
        CHECK(first && second);unsigned invalid=0;
        auto reject=[&](const uint8_t* record,unsigned word,uint32_t value){auto data=image.descriptor;const size_t at=static_cast<size_t>(record-view.image)+word*4;
            for(unsigned i=0;i<4;++i)data.at(at+i)=static_cast<uint8_t>(value>>(i*8));bool rejected=false;
            try{mcu::lqemu::makeCheckedStm32ExtiAdapter(data);}catch(const std::runtime_error&){rejected=true;}CHECK(rejected);++invalid;};
        reject(first,1,UINT32_MAX);reject(first,2,gpioName);reject(second,1,lq_chip_word(first,1));
        reject(first,0,(extiIndex+1)%lq_chip_count(&view,LQ_CHIP_PERIPHERAL));reject(extiRecord,2,gpioName);reject(second,2,lq_chip_word(first,2));CHECK(invalid==6);
        // Provisional pad updates are sampled only at the explicit accepted
        // publication point; grouped IRQ remains high until its last PR clears.
        auto probe=mcu::lqemu::makeCheckedStm32ExtiAdapter(image.descriptor);auto modules=probe->createModules();
        auto* irqSource=dynamic_cast<mcu::lqemu::CheckedIrqSource*>(probe.get());CHECK(irqSource);
        QemuModule *b=nullptr,*sys=nullptr,*exti=nullptr;
        for(const auto& m:modules){if(m->kind()==ModuleKind::Gpio && m->index()==1)b=m.get();
            if(m->kind()==ModuleKind::IoMux)(m->index()==0?sys:exti)=m.get();}
        CHECK(b && sys && exti);
        sys->writeRegister(sys->memStart()+8,0x10);exti->writeRegister(exti->memStart(),2);exti->writeRegister(exti->memStart()+8,2);
        b->setInputLevel(1,true);b->setInputLevel(1,false);CHECK(irqSource->sampleCheckedIrqs(0).empty());
        b->setInputLevel(1,true);auto irqs=irqSource->sampleCheckedIrqs(1);CHECK(irqs.size()==1 && irqs[0].line==7 && irqs[0].level);
        CHECK(irqSource->sampleCheckedIrqs(2).empty());exti->writeRegister(exti->memStart()+20,2);
        irqs=irqSource->sampleCheckedIrqs(3);CHECK(irqs.size()==1 && irqs[0].line==7 && !irqs[0].level);
        exti->writeRegister(exti->memStart(),0x120);exti->writeRegister(exti->memStart()+16,0x120);
        irqs=irqSource->sampleCheckedIrqs(4);CHECK(irqs.size()==1 && irqs[0].line==23 && irqs[0].level);
        exti->writeRegister(exti->memStart()+20,0x20);CHECK(irqSource->sampleCheckedIrqs(5).empty());
        exti->writeRegister(exti->memStart()+20,0x100);irqs=irqSource->sampleCheckedIrqs(6);CHECK(irqs.size()==1 && !irqs[0].level);
        uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);lease=m.owner;}CHECK(ram);
        auto word=[&](unsigned at){uint32_t v;std::memcpy(&v,ram+at,4);return v;};
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);components::FixedVolt* source=nullptr;
        session.components().registerFactory("stm32-exti",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
        session.components().registerFactory("v",[&](const ComponentParams&){auto out=std::make_unique<components::FixedVolt>(Pin{"p"},0,true);source=out.get();return out;});
        const auto chip=session.addComponent("stm32-exti",{}),v=session.addComponent("v",{});session.connectWire(chip,"PB1",v,"p");
        unsigned observed=0;
        session.scheduler().scheduleAt(5000,[&]{source->setVoltage(3.3);source->setVoltage(0);session.scheduler().markDirty(v);});
        session.scheduler().scheduleAt(9000,[&]{CHECK(word(0)==0 && word(12)==0x5a);++observed;});
        session.scheduler().scheduleAt(10000,[&]{source->setVoltage(3.3);session.scheduler().markDirty(v);});
        session.scheduler().scheduleAt(15000,[&]{CHECK(word(0)==1 && word(4)==23 && word(8)==2);++observed;});
        session.scheduler().scheduleAt(20000,[&]{source->setVoltage(0);session.scheduler().markDirty(v);});
        session.scheduler().scheduleAt(25000,[&]{CHECK(word(0)==2 && word(4)==23 && word(8)==2);++observed;});
        session.scheduler().scheduleAt(30000,[&]{session.scheduler().pause();});
        session.scheduler().setRealTimeRate(std::stod(argv[4]));session.scheduler().pause();session.scheduler().start();
        session.loadCheckedMcuFirmware(chip,std::move(image));session.scheduler().resume();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
        while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        session.scheduler().submitOwnerTask([&]{CHECK(observed==3 && word(0)==2);auto* component=session.mcuComponentForTesting(chip);CHECK(component->firmwareRunning() && !component->arenaBridge().isOpen());}).get();
        session.stopSimulation();CHECK(lease.expired());
        std::cout<<"Checked STM32 EXTI: hz="<<hz<<" input=PB1 rise=10000 fall=20000 handlers=2 ipsr=23 pr=2 ack=1 wfi=1 provisional=ignored grouped=last-clear invalid=6 arena=absent leases=retired\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
