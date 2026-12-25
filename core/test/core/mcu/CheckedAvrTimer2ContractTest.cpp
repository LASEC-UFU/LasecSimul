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
    auto image=loadCheckedFirmwareFile(file);CHECK(image.model=="atmega328p");auto adapter=makeCheckedAvrGpioAdapter(image.descriptor);auto modules=adapter->createModules();
    CHECK(modules.size()==12 && adapter->memoryRegions().size()==12);
    auto* epoch=dynamic_cast<CheckedEpochSource*>(adapter.get());auto* irqs=dynamic_cast<CheckedIrqSource*>(adapter.get());
    auto* accept=dynamic_cast<CheckedIrqAcceptance*>(adapter.get());CHECK(epoch && irqs && accept);
    auto ns=[](uint64_t c){return (c*125+1)/2;};uint64_t origin=0;
    auto module=[&](unsigned a)->lasecsimul::QemuModule*{auto it=std::find_if(modules.begin(),modules.end(),[&](auto& m){return m->owns(0x800000+a);});CHECK(it!=modules.end());return it->get();};
    auto read=[&](unsigned a,uint64_t c){return dynamic_cast<CheckedSubwordModule*>(module(a))->readCheckedWidth(0x800000+a,1,origin+ns(c));};
    auto write=[&](unsigned a,unsigned v,uint64_t c){dynamic_cast<CheckedSubwordModule*>(module(a))->writeCheckedWidth(0x800000+a,v,1,origin+ns(c));};
    auto reset=[&]{for(auto& m:modules)m->reset();epoch->startCheckedEpoch(origin);};
    auto level=[&](unsigned id,uint64_t c){auto values=irqs->sampleCheckedIrqs(origin+ns(c));CHECK(values.size()==10);auto it=std::find_if(values.begin(),values.end(),[&](auto& v){return v.line==id;});CHECK(it!=values.end());return it->level;};
    refused([&]{read(0xb2,0);});reset();write(0x45,2,7);write(0x81,2,7);write(0xb1,2,7);write(0x43,0x81,101);
    CHECK(read(0x46,10001)==12 && read(0x84,10001)==12 && read(0xb2,10001)==226 && read(0x43,10001)==0x81);
    write(0x43,0,10001);CHECK(read(0x46,10009)==13 && read(0x84,10009)==13 && read(0xb2,10009)==227);
    write(0x43,0x82,10009);CHECK(read(0x46,10017)==14 && read(0x84,10017)==14 && read(0xb2,10017)==227 && read(0x43,10017)==0x82);
    refused([&]{write(0x43,4,99999);});CHECK(read(0xb2,10017)==227 && read(0x46,10017)==14);
    write(0x43,0x83,10017);CHECK(read(0x46,20000)==14 && read(0x84,20000)==14 && read(0xb2,20000)==227 && read(0x43,20000)==0x83);
    write(0x43,0,20000);CHECK(read(0x46,20008)==15 && read(0x84,20008)==15 && read(0xb2,20008)==228);
    epoch->stopCheckedEpoch();reset();write(0xb3,35,0);write(0xb4,200,0);write(0xb2,0,0);write(0xb0,2,0);write(0x70,2,0);write(0xb1,3,7);
    CHECK(module(0xb0)->nextWakeupDelayNs(ns(7))==ns(1152)-ns(7));CHECK(!level(6,1151));module(0xb0)->onWakeup(ns(1152));CHECK(level(6,1152));
    accept->acceptCheckedIrq(6,ns(1152));CHECK(!level(6,1152));
    refused([&]{write(0xb6,32,99999);});refused([&]{read(0xb5,99999);});
    refused([&]{dynamic_cast<CheckedSubwordModule*>(module(0xb2))->readCheckedWidth(0x8000b2,2,ns(99999));});CHECK(read(0xb2,1152)==0);
    epoch->stopCheckedEpoch();reset();write(0x46,255,0);write(0x45,1,0);write(0x6e,1,0);
    write(0x89,0,0);write(0x88,4,0);write(0x85,0,0);write(0x84,3,0);write(0x81,9,0);write(0x6f,2,0);
    write(0xb3,4,0);write(0xb2,3,0);write(0xb0,2,0);write(0xb1,1,0);write(0x70,2,0);
    CHECK(level(15,2) && level(10,2) && level(6,2));refused([&]{accept->acceptCheckedIrq(0,ns(99999));});
    CHECK(level(15,2) && level(10,2) && level(6,2));accept->acceptCheckedIrq(6,ns(2));CHECK(level(15,2) && level(10,2) && !level(6,2));
    accept->acceptCheckedIrq(10,ns(2));CHECK(level(15,2) && !level(10,2));accept->acceptCheckedIrq(15,ns(2));CHECK(!level(15,2));
    epoch->stopCheckedEpoch();origin=1000000000003;reset();CHECK(!read(0xb2,0) && !read(0x37,0) && !read(0x70,0) && !read(0x43,0));
    epoch->stopCheckedEpoch();std::cout<<"AVR Timer2/Core contracts: PSRASY=separate PSRSYNC=separate GTCCR=atomicThreeTimers IRQ=threeSourcesIndependent deadline=1152 reset=epoch\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
