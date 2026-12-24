// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedSam3xAdapter.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include <iostream>
using namespace lasecsimul;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F>void refused(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}CHECK(rejected);}
int main(int argc,char** argv){try{
    CHECK(argc==2);auto adapter=makeCheckedSam3xAdapter(mcu::readCheckedChipDescriptorFile(argv[1]));auto modules=adapter->createModules();
    CHECK(modules.size()==10 && adapter->pinMap().size()==103 && modules[9]->kind()==ModuleKind::Adc);
    auto* clock=dynamic_cast<CheckedClockSource*>(adapter.get());auto* irq=dynamic_cast<CheckedIrqSource*>(adapter.get());
    auto* inputs=dynamic_cast<CheckedAcceptedInputs*>(adapter.get());CHECK(clock && irq && inputs);
    auto read=[&](unsigned slot,uint32_t o,uint64_t at){return dynamic_cast<CheckedTimedModule*>(modules[slot].get())->readCheckedAt(modules[slot]->memStart()+o,at);};
    auto write=[&](unsigned slot,uint32_t o,uint32_t v,uint64_t at){modules[slot]->writeRegisterAt(modules[slot]->memStart()+o,v,at);};
    auto commit=[&](uint64_t at,bool success){const auto r=clock->prepareClock(at);CHECK(r && !r->nativeChange);clock->finishClock(r->token,success);};
    clock->startClock(0);write(9,4,0x100,0);write(9,0x10,128,0);refused([&]{write(9,0,2,0);});
    write(0,0x100,0x20,0);commit(0,false);CHECK(read(0,0x108,0)==0);refused([&]{write(9,0,2,0);});
    write(0,0x100,0x20,0);commit(0,true);CHECK(read(0,0x108,0)==0x20);
    write(9,0x14,128,0);write(3,0,1u<<16,0);write(3,0x10,1u<<16,0);write(3,0x30,1u<<16,0);
    double volts=0,ohms=0;CHECK(modules[3]->pinAnalog(16,volts,ohms) && volts==3.3);
    write(9,0x10,128,0);CHECK(!modules[3]->isOutputEnabled(16) && !modules[3]->pinAnalog(16,volts,ohms));
    modules[3]->setInputVoltageAt(16,1.65,500);inputs->acceptInputs(0);write(9,0x24,1u<<24,0);write(9,0,2,0);
    CHECK(modules[9]->nextWakeupDelayNs(0)==1000);inputs->acceptInputs(500);
    modules[3]->setInputVoltageAt(16,2.475,2000);inputs->acceptInputs(999);modules[9]->onWakeup(1000);
    CHECK(modules[9]->nextWakeupDelayNs(1000)==23000 && !irq->sampleCheckedIrqs(1000).back().level);
    inputs->acceptInputs(2000);modules[9]->onWakeup(23999);CHECK(!irq->sampleCheckedIrqs(23999).back().level);
    modules[9]->onWakeup(24000);const auto signals=irq->sampleCheckedIrqs(24000);
    CHECK(signals.size()==7 && signals.back().line==37 && signals.back().level);
    CHECK(read(9,0x20,24000)==2048 && !irq->sampleCheckedIrqs(24000).back().level);
    write(9,0x14,128,24000);CHECK(modules[3]->isOutputEnabled(16));
    write(9,0x10,128,24000);write(9,0,2,24000);const auto due=modules[9]->nextWakeupDelayNs(24000);
    write(0,0x104,0x20,24000);refused([&]{clock->prepareClock(24000);});
    CHECK(read(0,0x108,24000)==0); // staged PMC view, committed ADC is retained
    CHECK(modules[9]->nextWakeupDelayNs(24000)==due);
    clock->stopClock();clock->startClock(30000);CHECK(read(0,0x108,30000)==0 && read(9,0x18,30000)==0);
    CHECK(modules[9]->nextWakeupDelayNs(30000)==QemuModule::kNoWakeup && !irq->sampleCheckedIrqs(30000).back().level);
    clock->stopClock();std::cout<<"SAM ADC PROFILE pins=103 modules=10 IRQ37=level sample=accepted-phase future-input=held ownership=restored clock-rollback=kept restart=reset\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
