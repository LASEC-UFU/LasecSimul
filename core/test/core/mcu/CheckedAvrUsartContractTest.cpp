// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedAvrGpioAdapter.hpp"
#include "mcu/lqemu/CheckedEpochSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedIrqAcceptance.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "mcu/lqemu/CheckedSubwordModule.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace lasecsimul;using namespace lasecsimul::mcu;using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F> static void refused(F action){bool caught=false;try{action();}catch(const std::exception&){caught=true;}CHECK(caught);}
int main(int argc,char** argv){try{
    CHECK(argc==4);CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    auto image=loadCheckedFirmwareFile(file);CHECK(image.model=="atmega328p" || image.model=="atmega32u4");const bool u4=image.model=="atmega32u4";const unsigned rx=u4?2:0,tx=rx+1,offset=u4?8:0,irqOffset=u4?7:0;auto adapter=makeCheckedAvrGpioAdapter(image.descriptor);auto modules=adapter->createModules();
    CHECK(modules.size()==(u4?20u:14u) && adapter->memoryRegions().size()==(u4?20u:14u));
    auto* epoch=dynamic_cast<CheckedEpochSource*>(adapter.get());auto* irqs=dynamic_cast<CheckedIrqSource*>(adapter.get());
    auto* ack=dynamic_cast<CheckedIrqAcceptance*>(adapter.get());auto* inputs=dynamic_cast<CheckedAcceptedInputs*>(adapter.get());CHECK(epoch && irqs && ack && inputs);
    auto find=[&](unsigned a)->QemuModule*{for(auto& m:modules)if(m->owns(0x800000+a))return m.get();throw std::runtime_error("unmapped register");};
    auto* uart=find(0xc0+offset);auto* gpio=find(0x29);uint64_t origin=0;auto ns=[&](uint64_t c){return origin+(c*125+1)/2;};
    auto read=[&](unsigned a,uint64_t c){a+=a>=0xc0?offset:0;return dynamic_cast<CheckedSubwordModule*>(find(a))->readCheckedWidth(0x800000+a,1,ns(c));};
    auto write=[&](unsigned a,unsigned v,uint64_t c){a+=a>=0xc0?offset:0;dynamic_cast<CheckedSubwordModule*>(find(a))->writeCheckedWidth(0x800000+a,v,1,ns(c));};
    auto irq=[&](unsigned id,uint64_t at){auto list=irqs->sampleCheckedIrqs(at);CHECK(list.size()==(u4?21u:14u));id+=irqOffset;for(auto& line:list)if(line.line==id)return line.level;throw std::runtime_error("missing IRQ");};
    refused([&]{read(0xc0,0);});
    for(unsigned round=0;round<2;++round){
        origin=round?UINT64_C(1000000000003):0;for(auto& m:modules)m->reset();epoch->startCheckedEpoch(origin);
        CHECK(read(0xc0,0)==32 && read(0xc2,0)==6);uint8_t byte=0xee;CHECK(!uart->drainMonitorByte(true,byte) && byte==0xee);
        gpio->setInputLevelAt(rx,true,ns(0));inputs->acceptInputs(ns(0));write(0x2a,1u<<rx,0);write(0x2b,1u<<tx,0);CHECK(gpio->isOutputEnabled(rx) && !gpio->isOutputEnabled(tx));
        write(0xc4,3,0);write(0xc1,0xf8,0);CHECK(!gpio->isOutputEnabled(rx) && gpio->isOutputEnabled(tx) && gpio->outputLevel(tx));
        CHECK(irq(18,ns(0)) && !irq(17,ns(0)) && !irq(19,ns(0)));
        write(0xc6,0x55,5);gpio->setInputLevelAt(rx,gpio->outputLevel(tx),ns(5));inputs->acceptInputs(ns(5));
        write(0xc6,0xa6,6);write(0xc6,0x33,7);CHECK(!irq(18,ns(7)));write(0xc1,0xf0,8);
        CHECK(gpio->isOutputEnabled(tx));refused([&]{write(0xc2,0x26,99999);});if(u4){CHECK(read(0xc3,8)==0);refused([&]{write(0xc3,1,99999);});}else refused([&]{read(0xc3,99999);});
        refused([&]{dynamic_cast<CheckedSubwordModule*>(uart)->readCheckedWidth(0x8000c0+offset,2,ns(99999));});CHECK(read(0xc0,8)==0);
        uint64_t now=ns(8);unsigned wakes=0;
        while(true){auto delay=uart->nextWakeupDelayNs(now);if(delay==QemuModule::kNoWakeup)break;CHECK(++wakes<100);now+=delay;uart->onWakeup(now);
            gpio->setInputLevelAt(rx,gpio->outputLevel(tx),now);inputs->acceptInputs(now);
        }
        CHECK(now==ns(1285) && !gpio->isOutputEnabled(tx) && !gpio->isOutputEnabled(rx));
        CHECK(irq(17,now) && irq(18,now) && irq(19,now));ack->acceptCheckedIrq(17+irqOffset,now);CHECK(irq(17,now));
        ack->acceptCheckedIrq(19+irqOffset,now);CHECK(!irq(19,now) && irq(17,now));
        CHECK(read(0xc6,1285)==0x55 && irq(17,now) && read(0xc6,1285)==0xa6 && !irq(17,now));
        CHECK(uart->drainMonitorByte(true,byte) && byte==0x55);uart->beginMonitorDrain(true);CHECK(uart->drainMonitorByte(true,byte) && byte==0xa6);uart->endMonitorDrain(true,false);
        CHECK(uart->drainMonitorByte(true,byte) && byte==0xa6 && !uart->drainMonitorByte(true,byte));
        CHECK(uart->drainMonitorByte(false,byte) && byte==0x55 && uart->drainMonitorByte(false,byte) && byte==0xa6 && !uart->drainMonitorByte(false,byte));
        write(0xc1,0xc0,1285);CHECK(gpio->isOutputEnabled(rx));
        refused([&]{uart->injectRxBytes(&byte,1);});epoch->stopCheckedEpoch();CHECK(uart->nextWakeupDelayNs(now)==QemuModule::kNoWakeup);refused([&]{read(0xc0,1285);});
    }
    std::cout<<"AVR USART/Core contracts: bits=64 cycles=1285 IRQ=threeIndependent mux=chipSpecific TXDIS=drains RX=twoWords monitor=rollback epochs=2 failures=atomic\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
