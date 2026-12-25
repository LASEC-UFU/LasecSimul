// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedAvrGpioAdapter.hpp"
#include "mcu/lqemu/CheckedEpochSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedIrqAcceptance.hpp"
#include "mcu/lqemu/CheckedSubwordModule.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace lasecsimul::mcu;using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F> static void refused(F action){bool caught=false;try{action();}catch(const std::exception&){caught=true;}CHECK(caught);}
int main(int argc,char** argv){try{
    CHECK(argc==4);CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    auto image=loadCheckedFirmwareFile(file);CHECK(image.model=="atmega32u4");
    auto adapter=makeCheckedAvrGpioAdapter(image.descriptor);auto modules=adapter->createModules();
    CHECK(modules.size()==19 && adapter->memoryRegions().size()==19);
    auto* epoch=dynamic_cast<CheckedEpochSource*>(adapter.get());auto* irqs=dynamic_cast<CheckedIrqSource*>(adapter.get());
    auto* accept=dynamic_cast<CheckedIrqAcceptance*>(adapter.get());CHECK(epoch && irqs && accept);
    auto ns=[](uint64_t c){return (c*125+1)/2;};
    auto module=[&](unsigned a)->lasecsimul::QemuModule*{auto it=std::find_if(modules.begin(),modules.end(),[&](auto& m){return m->owns(0x800000+a);});CHECK(it!=modules.end());return it->get();};
    uint64_t origin=0;
    auto read=[&](unsigned a,uint64_t cycle){auto* m=dynamic_cast<CheckedSubwordModule*>(module(a));CHECK(m);return m->readCheckedWidth(0x800000+a,1,origin+ns(cycle));};
    auto write=[&](unsigned a,unsigned v,uint64_t cycle){auto* m=dynamic_cast<CheckedSubwordModule*>(module(a));CHECK(m);m->writeCheckedWidth(0x800000+a,v,1,origin+ns(cycle));};
    auto reset=[&]{for(auto& m:modules)m->reset();epoch->startCheckedEpoch(origin);};
    auto level=[&](unsigned id,uint64_t cycle){auto values=irqs->sampleCheckedIrqs(origin+ns(cycle));CHECK(values.size()==18);auto it=std::find_if(values.begin(),values.end(),[&](auto& v){return v.line==id;});CHECK(it!=values.end());return it->level;};
    refused([&]{read(0x94,0);});reset();
    write(0x85,0x12,0);write(0x95,0x34,0);write(0x84,0x56,0);write(0x94,0x78,0);
    CHECK(read(0x84,0)==0x56 && read(0x85,0)==0x12 && read(0x94,0)==0x78 && read(0x95,0)==0x34);
    refused([&]{read(0x93,999);});refused([&]{write(0x90,0x80,999);});CHECK(read(0x94,0)==0x78);
    epoch->stopCheckedEpoch();reset();write(0x45,2,7);write(0x81,2,7);write(0x91,2,7);write(0x43,0x81,101);
    CHECK(read(0x46,10001)==12 && read(0x84,10001)==12 && read(0x94,10001)==12);
    refused([&]{write(0x43,2,20000);});CHECK(read(0x46,10001)==12 && read(0x84,10001)==12 && read(0x94,10001)==12);
    write(0x43,0,10001);CHECK(read(0x46,10065)==20 && read(0x84,10065)==20 && read(0x94,10065)==20);
    epoch->stopCheckedEpoch();reset();
    write(0x89,1,0);write(0x88,0x23,0);write(0x99,1,0);write(0x98,0x24,0);
    for(unsigned base:{0x80u,0x90u}){write(base+5,0,0);write(base+4,0,0);} // Suppress the first compare at zero.
    write(0x6f,2,0);write(0x71,2,0);write(0x81,10,7);write(0x91,10,7);
    CHECK(module(0x90)->nextWakeupDelayNs(ns(7))==ns(2344)-ns(7));
    CHECK(module(0x80)->nextWakeupDelayNs(ns(7))==ns(2336)-ns(7));
    CHECK(!level(31,2335) && !level(16,2335));module(0x80)->onWakeup(ns(2336));CHECK(level(16,2336) && !level(31,2336));
    module(0x90)->onWakeup(ns(2344));CHECK(level(31,2344) && level(16,2344));
    accept->acceptCheckedIrq(31,ns(2344));CHECK(!level(31,2344) && level(16,2344));accept->acceptCheckedIrq(16,ns(2344));
    epoch->stopCheckedEpoch();reset();write(0x46,255,0);write(0x45,1,0);write(0x6e,1,0);
    for(unsigned base:{0x80u,0x90u}){write(base+9,0,0);write(base+8,4,0);write(base+5,0,0);write(base+4,3,0);write(base+1,9,0);}
    write(0x6f,2,0);write(0x71,2,0);CHECK(level(22,2) && level(16,2) && level(31,2));
    refused([&]{accept->acceptCheckedIrq(0,ns(99999));});CHECK(level(22,2) && level(16,2) && level(31,2));
    accept->acceptCheckedIrq(31,ns(2));CHECK(level(22,2) && level(16,2) && !level(31,2));
    accept->acceptCheckedIrq(16,ns(2));CHECK(level(22,2) && !level(16,2));accept->acceptCheckedIrq(22,ns(2));CHECK(!level(22,2));
    epoch->stopCheckedEpoch();origin=1000000000003;reset();CHECK(!read(0x94,0) && !read(0x95,0) && !read(0x38,0) && !read(0x71,0));
    CHECK(!level(31,0));epoch->stopCheckedEpoch();refused([&]{read(0x94,1);});
    std::cout<<"AVR Timer3/Core contracts: TEMP=independent GTCCR=threeTimersAtomic IRQ=threeSourcesIndependent deadlines=2336,2344 reset=epoch\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
