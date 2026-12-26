// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedAvrGpioAdapter.hpp"
#include "mcu/lqemu/CheckedEpochSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedIrqAcceptance.hpp"
#include "mcu/lqemu/CheckedSubwordModule.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include <iostream>
#include <stdexcept>
using namespace lasecsimul;using namespace lasecsimul::mcu;using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F> static void refused(F action){bool caught=false;try{action();}catch(const std::exception&){caught=true;}CHECK(caught);}
int main(int argc,char** argv){try{
    CHECK(argc==4);CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto image=loadCheckedFirmwareFile(file);CHECK(image.model=="atmega32u4");
    auto adapter=makeCheckedAvrGpioAdapter(image.descriptor);auto modules=adapter->createModules();CHECK(modules.size()==24 && adapter->memoryRegions().size()==24);
    auto* epoch=dynamic_cast<CheckedEpochSource*>(adapter.get());auto* irqs=dynamic_cast<CheckedIrqSource*>(adapter.get());auto* ack=dynamic_cast<CheckedIrqAcceptance*>(adapter.get());CHECK(epoch && irqs && ack);
    auto find=[&](unsigned a)->QemuModule*{for(auto& m:modules)if(m->owns(0x800000+a))return m.get();throw std::runtime_error("unmapped register");};
    uint64_t origin=0;auto ns=[&](uint64_t half){return origin+(half*125+3)/4;};
    auto read=[&](unsigned a,uint64_t half){return dynamic_cast<CheckedSubwordModule*>(find(a))->readCheckedWidth(0x800000+a,1,ns(half));};
    auto write=[&](unsigned a,unsigned v,uint64_t half){dynamic_cast<CheckedSubwordModule*>(find(a))->writeCheckedWidth(0x800000+a,v,1,ns(half));};
    auto word=[&](unsigned a,unsigned v,uint64_t half){write(0xbf,v/256,half);write(a,v%256,half);};
    auto level=[&](unsigned id,uint64_t half){auto list=irqs->sampleCheckedIrqs(ns(half));CHECK(list.size()==21);for(auto& l:list)if(l.line==id)return l.level;throw std::runtime_error("missing IRQ");};
    refused([&]{read(0xc1,0);});auto* t=find(0xbe);
    for(unsigned round=0;round<2;++round){
        origin=round?UINT64_C(1000000000003):0;for(auto& m:modules)m->reset();epoch->startCheckedEpoch(origin);
        CHECK(read(0xd1,0)==255 && !read(0xbf,0) && !read(0xc1,0));
        word(0xd1,511,0);word(0xcf,257,0);word(0xd0,258,0);word(0xd2,259,0);word(0xbe,257,0);write(0xc1,0x41,0);write(0x72,0xe4,0);write(0x45,1,0);
        CHECK(t->nextWakeupDelayNs(ns(0))==ns(3)-ns(0));t->onWakeup(ns(3));CHECK(read(0xbe,5)==0);
        CHECK(read(0xbe,6)==1 && read(0xbf,6)==1);CHECK(!level(37,8) && !level(38,9));CHECK(level(38,10) && !level(39,11) && level(39,12));
        ack->acceptCheckedIrq(38,ns(12));CHECK(level(38,17) && !level(38,18) && level(39,18));
        CHECK(read(0xd1,18)==255 && read(0xbf,18)==1);write(0xd0,0,18);CHECK(read(0xd0,18)==0 && read(0xbf,18)==1);
        CHECK(read(0x46,18)==9);write(0x43,0x81,18);CHECK(read(0x46,100)==9 && read(0x43,100)==0x81);
        CHECK(read(0xbe,100)==48 && read(0xbf,100)==1); // 304, independently of TSM on Timer0/1/3.
        write(0xc1,0x41,100);CHECK(read(0xc1,100)==1);refused([&]{write(0xc0,0x80,99999);});refused([&]{write(0xc3,2,99999);});refused([&]{read(0xd3,99999);});
        refused([&]{dynamic_cast<CheckedSubwordModule*>(t)->readCheckedWidth(0x8000be,2,ns(99999));});CHECK(read(0xbe,100)==48 && read(0xbf,100)==1);
        CHECK(t->nextWakeupDelayNs(ns(100))==ns(103)-ns(100));t->onWakeup(ns(103));CHECK(read(0xbe,106)==51 && read(0xbf,106)==1);
        epoch->stopCheckedEpoch();CHECK(t->nextWakeupDelayNs(ns(106))==QemuModule::kNoWakeup);refused([&]{read(0xbe,106);});
    }
    std::cout<<"AVR Timer4/Core contracts: halfClock=32MHz sync=3+3 high=shared IRQ=fourSources PSR4=separate TSM=independent epochs=2 width=byte failures=atomic\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
