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
    auto image=loadCheckedFirmwareFile(file);CHECK(image.model=="atmega32u4");auto adapter=makeCheckedAvrGpioAdapter(image.descriptor);auto modules=adapter->createModules();
    CHECK(modules.size()==19 && adapter->memoryRegions().size()==19);
    auto* epoch=dynamic_cast<CheckedEpochSource*>(adapter.get());auto* irqs=dynamic_cast<CheckedIrqSource*>(adapter.get());
    auto* accept=dynamic_cast<CheckedIrqAcceptance*>(adapter.get());auto* inputs=dynamic_cast<CheckedAcceptedInputs*>(adapter.get());CHECK(epoch && irqs && accept && inputs);
    uint64_t origin=0;auto ns=[&](uint64_t c){return origin+(c*125+1)/2;};
    auto module=[&](unsigned a)->lasecsimul::QemuModule*{auto it=std::find_if(modules.begin(),modules.end(),[&](auto& m){return m->owns(0x800000+a);});CHECK(it!=modules.end());return it->get();};
    auto read=[&](unsigned a,uint64_t c){return dynamic_cast<CheckedSubwordModule*>(module(a))->readCheckedWidth(0x800000+a,1,ns(c));};
    auto write=[&](unsigned a,unsigned v,uint64_t c){dynamic_cast<CheckedSubwordModule*>(module(a))->writeCheckedWidth(0x800000+a,v,1,ns(c));};
    auto level=[&](uint64_t c){auto list=irqs->sampleCheckedIrqs(ns(c));CHECK(list.size()==18);for(auto l:list)if(l.line==28)return l.level;throw std::runtime_error("missing ADC IRQ");};
    refused([&]{read(0x7a,0);});unsigned conversions=0;
    for(unsigned e=0;e<2;++e){origin=e?1000000000003:0;
        for(unsigned ch:{0u,1u,4u,5u,6u,7u,8u,9u,10u,11u,12u,13u})for(unsigned ref=0;ref<2;++ref){
            for(auto& m:modules)m->reset();epoch->startCheckedEpoch(origin);
            const unsigned port=ch<8?4:ch<11?2:0,bit=ch<8?ch:ch<11?(ch==8?4:ch==9?6:7):ch-7,pin=0x23+3*port,mux=ch<8?ch:ch+24;
            auto voltage=[&](double v,uint64_t c){module(pin)->setInputVoltageAt(bit,v,ns(c));inputs->acceptInputs(ns(c));};
            voltage(5,0);CHECK(read(pin,0)&(1u<<bit));write(ch<8?0x7e:0x7d,1u<<(ch<8?ch:ch-8),0);CHECK(!(read(pin,0)&(1u<<bit)));
            CHECK(!read(0x78,0) && !read(0x79,0) && !level(0));write(0x7b,mux&32,0);write(0x7c,(ref?0xc0:0x40)|(mux&31),0);write(0x7a,0xcf,7);
            auto* adc=module(0x78);CHECK(adc->nextWakeupDelayNs(ns(7))==ns(71)-ns(7));adc->onWakeup(ns(71));
            CHECK(adc->nextWakeupDelayNs(ns(71))==ns(1799)-ns(71));voltage(1.28,1799);adc->onWakeup(ns(1799));voltage(0,1800);
            CHECK(!level(3270));adc->onWakeup(ns(3271));CHECK(level(3271));
            const unsigned wanted=ref?511:261;CHECK(read(0x78,3271)==(wanted&255) && read(0x79,3271)==(wanted>>8));
            accept->acceptCheckedIrq(28,ns(3271));CHECK(!level(3271));
            refused([&]{write(0x7b,128,99999);});refused([&]{write(0x7b,1,99999);});
            refused([&]{dynamic_cast<CheckedSubwordModule*>(adc)->readCheckedWidth(0x800078,2,ns(99999));});CHECK(read(0x7a,3271)==0x8f);
            epoch->stopCheckedEpoch();refused([&]{read(0x7a,3271);});++conversions;
        }
    }
    std::cout<<"AVR ADC32U4/Core contracts: channels=12 references=2 conversions="<<conversions<<" sample=1799 completion=3271 DIDR=0+2 IRQ=28 epochs=2 width=byte failures=atomic\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
