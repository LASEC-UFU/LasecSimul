// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedAvrGpioAdapter.hpp"
#include "mcu/lqemu/CheckedEpochSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedIrqAcceptance.hpp"
#include "mcu/lqemu/CheckedSubwordModule.hpp"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace lasecsimul::mcu;using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F> static void refused(F action){bool caught=false;try{action();}catch(const std::exception&){caught=true;}CHECK(caught);}
int main(int argc,char** argv){try{
    CHECK(argc==4);CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    auto image=loadCheckedFirmwareFile(file);const bool u4=image.model=="atmega32u4";const unsigned ports=u4?5:3;
    auto adapter=makeCheckedAvrGpioAdapter(image.descriptor);CHECK(adapter->memoryRegions().size()==ports+(u4?19u:11u));
    auto modules=adapter->createModules();auto* epoch=dynamic_cast<CheckedEpochSource*>(adapter.get());
    auto* irqs=dynamic_cast<CheckedIrqSource*>(adapter.get());auto* accept=dynamic_cast<CheckedIrqAcceptance*>(adapter.get());CHECK(epoch && irqs && accept);
    auto* zero=dynamic_cast<CheckedSubwordModule*>(modules[ports].get());auto* one=dynamic_cast<CheckedSubwordModule*>(modules[ports+3].get());
    auto* flags=dynamic_cast<CheckedSubwordModule*>(modules[ports+4].get());auto* mask=dynamic_cast<CheckedSubwordModule*>(modules[ports+5].get());
    CHECK(zero && one && flags && mask);auto ns=[](uint64_t cycle){return (cycle*125+1)/2;};
    auto w0=[&](unsigned a,unsigned v,uint64_t cycle){zero->writeCheckedWidth(0x800000+a,v,1,ns(cycle));};
    auto w1=[&](unsigned a,unsigned v,uint64_t cycle){one->writeCheckedWidth(0x800000+a,v,1,ns(cycle));};
    auto r1=[&](unsigned a,uint64_t cycle){return one->readCheckedWidth(0x800000+a,1,ns(cycle));};
    auto reset=[&]{for(auto& module:modules)module->reset();epoch->startCheckedEpoch(0);};
    refused([&]{r1(0x84,0);});reset();w0(0x45,2,7);w1(0x81,3,7);w0(0x43,0x81,101);
    CHECK(zero->readCheckedWidth(0x800046,1,ns(10001))==12 && r1(0x84,10001)==1);
    refused([&]{w0(0x43,4,20000);});CHECK(zero->readCheckedWidth(0x800046,1,ns(10001))==12 && r1(0x84,10001)==1);
    w0(0x43,0,10001);CHECK(zero->readCheckedWidth(0x800046,1,ns(10065))==20 && r1(0x84,10065)==2);
    refused([&]{one->readCheckedWidth(0x800084,2,ns(10066));});refused([&]{w1(0x80,0x80,20000);});CHECK(r1(0x84,10065)==2);
    epoch->stopCheckedEpoch();reset();w1(0x89,1,0);w1(0x88,0x23,0);w1(0x85,0,0);w1(0x84,0,0);
    mask->writeCheckedWidth(0x80006f,2,1,0);w1(0x81,10,7);
    auto* timed=dynamic_cast<CheckedTimedModule*>(modules[ports+3].get());CHECK(timed);const auto due=ns(2336);
    CHECK(modules[ports+3]->nextWakeupDelayNs(ns(7))==due-ns(7));
    const unsigned line=u4?16:10;auto level=[&](unsigned id,uint64_t at){auto values=irqs->sampleCheckedIrqs(at);auto it=std::find_if(values.begin(),values.end(),[&](const auto& v){return v.line==id;});CHECK(it!=values.end());return it->level;};
    CHECK(!level(line,due-1));modules[ports+3]->onWakeup(due);CHECK(level(line,due));accept->acceptCheckedIrq(line,due);CHECK(!level(line,due));
    epoch->stopCheckedEpoch();reset();w0(0x46,255,0);w0(0x45,1,0);
    dynamic_cast<CheckedSubwordModule*>(modules[ports+2].get())->writeCheckedWidth(0x80006e,1,1,0);
    w1(0x89,0,0);w1(0x88,4,0);w1(0x85,0,0);w1(0x84,3,0);mask->writeCheckedWidth(0x80006f,2,1,0);w1(0x81,9,0);
    const unsigned zeroLine=u4?22:15;CHECK(level(zeroLine,ns(2)) && level(line,ns(2)));
    refused([&]{accept->acceptCheckedIrq(0,ns(99999));});CHECK(level(zeroLine,ns(2)) && level(line,ns(2)));
    accept->acceptCheckedIrq(line,ns(2));CHECK(level(zeroLine,ns(2)) && !level(line,ns(2)));
    accept->acceptCheckedIrq(zeroLine,ns(2));CHECK(!level(zeroLine,ns(2)));
    epoch->stopCheckedEpoch();std::cout<<"AVR Timer1/Core contracts: model="<<image.model<<" regions="<<adapter->memoryRegions().size()
        <<" width=byte GTCCR=atomicShared IRQ=independent deadline=2336 cycles reset=epoch failures=atomic\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
