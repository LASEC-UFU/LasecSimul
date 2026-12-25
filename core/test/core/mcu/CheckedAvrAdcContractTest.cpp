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
using namespace lasecsimul::mcu;using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F> static void refused(F action){bool caught=false;try{action();}catch(const std::exception&){caught=true;}CHECK(caught);}
int main(int argc,char** argv){try{
    CHECK(argc==4);CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    auto image=loadCheckedFirmwareFile(file);CHECK(image.model=="atmega328p");auto adapter=makeCheckedAvrGpioAdapter(image.descriptor);auto modules=adapter->createModules();
    CHECK(modules.size()==14 && adapter->memoryRegions().size()==14);
    auto* epoch=dynamic_cast<CheckedEpochSource*>(adapter.get());auto* irqs=dynamic_cast<CheckedIrqSource*>(adapter.get());
    auto* accept=dynamic_cast<CheckedIrqAcceptance*>(adapter.get());auto* inputs=dynamic_cast<CheckedAcceptedInputs*>(adapter.get());CHECK(epoch && irqs && accept && inputs);
    auto ns=[](uint64_t c){return (c*125+1)/2;};uint64_t origin=0;
    auto module=[&](unsigned a)->lasecsimul::QemuModule*{auto it=std::find_if(modules.begin(),modules.end(),[&](auto& m){return m->owns(0x800000+a);});CHECK(it!=modules.end());return it->get();};
    auto read=[&](unsigned a,uint64_t c){return dynamic_cast<CheckedSubwordModule*>(module(a))->readCheckedWidth(0x800000+a,1,origin+ns(c));};
    auto write=[&](unsigned a,unsigned v,uint64_t c){dynamic_cast<CheckedSubwordModule*>(module(a))->writeCheckedWidth(0x800000+a,v,1,origin+ns(c));};
    auto reset=[&]{for(auto& m:modules)m->reset();epoch->startCheckedEpoch(origin);};
    auto voltage=[&](double v,uint64_t c){module(0x26)->setInputVoltageAt(0,v,origin+ns(c));inputs->acceptInputs(origin+ns(c));};
    auto level=[&](unsigned id,uint64_t c){auto values=irqs->sampleCheckedIrqs(origin+ns(c));CHECK(values.size()==14);auto it=std::find_if(values.begin(),values.end(),[&](auto& v){return v.line==id;});CHECK(it!=values.end());return it->level;};
    refused([&]{read(0x7a,0);});reset();write(0x7a,0x87,0);
    refused([&]{write(0x7a,0xc7,1000);});CHECK(read(0x7a,0)==0x87);epoch->stopCheckedEpoch();reset();
    voltage(5,0);CHECK(read(0x26,0)&1);write(0x7e,1,0);CHECK(!(read(0x26,0)&1));
    write(0x7c,0x40,0);write(0x7a,0xcf,7);auto* adc=module(0x78);
    CHECK(adc->nextWakeupDelayNs(ns(7))==ns(71)-ns(7));adc->onWakeup(ns(71));
    CHECK(adc->nextWakeupDelayNs(ns(71))==ns(1799)-ns(71));
    voltage(2.5,1799);adc->onWakeup(ns(1799));voltage(2,1800);CHECK(!level(20,3270));adc->onWakeup(ns(3271));CHECK(level(20,3271));
    CHECK(read(0x78,3271)==0 && read(0x79,3271)==2);accept->acceptCheckedIrq(20,ns(3271));CHECK(!level(20,3271));
    refused([&]{write(0x7b,1,99999);});refused([&]{read(0x7d,99999);});
    refused([&]{dynamic_cast<CheckedSubwordModule*>(adc)->readCheckedWidth(0x800078,2,ns(99999));});CHECK(read(0x7a,3271)==0x8f);
    epoch->stopCheckedEpoch();reset();voltage(5,0);write(0x7c,0x40,0);write(0x7a,0xc8,0);
    write(0x46,205,0);write(0x45,1,0);write(0x6e,1,0);CHECK(level(20,51) && level(15,51));
    CHECK(read(0x78,51)==255);voltage(4,52);write(0x7a,0xd8,52);CHECK(!level(20,78));CHECK(level(20,79));
    CHECK(read(0x79,79)==3 && read(0x78,79)==255 && read(0x79,79)==3); // Lost conversion is not deferred.
    accept->acceptCheckedIrq(20,ns(79));CHECK(!level(20,79) && level(15,79));accept->acceptCheckedIrq(15,ns(79));CHECK(!level(15,79));
    write(0x7a,0xc8,80);CHECK(level(20,107));CHECK(read(0x78,107)==51 && read(0x79,107)==3);
    epoch->stopCheckedEpoch();origin=1000000000003;reset();CHECK(!read(0x78,0) && !read(0x79,0) && !read(0x7e,0) && !level(20,0));
    epoch->stopCheckedEpoch();std::cout<<"AVR ADC/Core contracts: sample=1799 completion=3271 DIDR=digitalOnly dataLock=loss IRQ=independent epoch=reset width=byte failures=atomic\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
