// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedAvrGpioAdapter.hpp"
#include "mcu/lqemu/CheckedEpochSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedSubwordModule.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include <iostream>
#include <stdexcept>
using namespace lasecsimul;using namespace lasecsimul::mcu;using namespace lasecsimul::mcu::lqemu;
#define CHECK(c) do{if(!(c))throw std::runtime_error("USB contract line "+std::to_string(__LINE__)+": " #c);}while(0)
template<class F>static void refused(F action){bool caught=false;try{action();}catch(const std::exception&){caught=true;}CHECK(caught);}
int main(int argc,char** argv){try{
    CHECK(argc==4);CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    auto image=loadCheckedFirmwareFile(file);auto adapter=makeCheckedAvrGpioAdapter(image.descriptor);auto modules=adapter->createModules();
    auto find=[&](unsigned a)->QemuModule*{for(auto& m:modules)if(m->owns(0x800000+a))return m.get();throw std::runtime_error("unmapped USB register");};
    if(image.model=="atmega328p"){
        CHECK(modules.size()==14 && adapter->memoryRegions().size()==14);for(unsigned a:{0x49u,0x52u,0xd7u,0xe0u})refused([&]{find(a);});
        std::cout<<"AVR USB contract: Uno unchanged regions=14 epochs=0\n";return 0;
    }
    CHECK(image.model=="atmega32u4" && modules.size()==24 && adapter->memoryRegions().size()==24);
    auto* epoch=dynamic_cast<CheckedEpochSource*>(adapter.get());auto* irqs=dynamic_cast<CheckedIrqSource*>(adapter.get());CHECK(epoch && irqs);
    uint64_t origin=0;auto ns=[&](uint64_t c){return origin+(c*125+1)/2;};
    auto read=[&](unsigned a,uint64_t c){return dynamic_cast<CheckedSubwordModule*>(find(a))->readCheckedWidth(0x800000+a,1,ns(c));};
    auto write=[&](unsigned a,unsigned v,uint64_t c){dynamic_cast<CheckedSubwordModule*>(find(a))->writeCheckedWidth(0x800000+a,v,1,ns(c));};
    refused([&]{read(0x49,0);});refused([&]{find(0xe9);});
    for(unsigned round=0;round<2;++round){
        origin=round?UINT64_C(1000000000003):0;if(!round)for(auto& m:modules)m->reset();epoch->startCheckedEpoch(origin);
        CHECK(read(0x49,0)==0 && read(0x52,0)==4 && read(0xd8,0)==32 && read(0xd9,0)==2 && read(0xe0,0)==1);
        CHECK(!dynamic_cast<CheckedSubwordModule*>(find(0xd7))->supportsCheckedWidth(0x8000d7,4,true));
        refused([&]{write(0xd7,256,0);});refused([&]{write(0x49,2,0);});
        write(0xd7,1,10);write(0xd8,0xa0,10);write(0x49,0x10,11);write(0x49,0x12,12);
        auto* clock=find(0x49);CHECK(clock->nextWakeupDelayNs(ns(12))==5000000);
        CHECK(read(0x49,80011)==0x12);clock->onWakeup(ns(80012));
        CHECK(read(0x49,80012)==0x13 && clock->nextWakeupDelayNs(ns(80012))==QemuModule::kNoWakeup);
        write(0xd8,0x90,80012);write(0xe0,0,80012);write(0xe2,13,80012);
        CHECK(read(0xe0,80012)==0 && read(0xe2,80012)==13 && read(0xe1,80012)==0 && read(0xd9,80012)==2);
        auto levels=irqs->sampleCheckedIrqs(ns(80012));CHECK(levels.size()==21);for(const auto& line:levels)CHECK(!line.level);
        refused([&]{write(0xe0,4,80012);});refused([&]{write(0xe3,0x81,80012);});
        CHECK(read(0xe0,80012)==0 && read(0xe3,80012)==0);epoch->stopCheckedEpoch();refused([&]{read(0x49,80013);});
    }
    std::cout<<"AVR USB contract: epochs=2 regions=24 irqs=21 nominalLockNs=5000000 VBUS=0 endpoints=unsupported\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
