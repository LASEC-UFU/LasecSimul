// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedSam3xAdapter.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace lasecsimul;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F>void refused(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}CHECK(rejected);}
int main(int argc,char** argv){try{
    CHECK(argc==2);const auto descriptor=mcu::readCheckedChipDescriptorFile(argv[1]);
    auto adapter=makeCheckedSam3xAdapter(descriptor);auto modules=adapter->createModules();
    CHECK(modules.size()==9 && adapter->memoryRegions().size()==9 && adapter->pinMap().size()==103);
    auto* clock=dynamic_cast<CheckedClockSource*>(adapter.get());auto* irq=dynamic_cast<CheckedIrqSource*>(adapter.get());CHECK(clock && irq);
    auto read=[&](unsigned slot,uint32_t offset,uint64_t at){return dynamic_cast<CheckedTimedModule*>(modules[slot].get())->readCheckedAt(modules[slot]->memStart()+offset,at);};
    auto write=[&](unsigned slot,uint32_t offset,uint32_t value,uint64_t at){modules[slot]->writeRegisterAt(modules[slot]->memStart()+offset,value,at);};
    auto commit=[&](uint64_t at,bool success=true){auto request=clock->prepareClock(at);CHECK(request && !request->nativeChange && request->hz==4000000);clock->finishClock(request->token,success);};
    refused([&]{read(8,0x800,0);});clock->startClock(0);refused([&]{clock->startClock(0);});refused([&]{adapter->createModules();});
    CHECK(read(8,0x800,0)==0x03004000 && read(0,0x1c,0)==0x10200800);
    const uint32_t led=1u<<27;
    write(4,0,led,0);write(4,0x60,led,0);write(4,0x10,led,0);write(4,0x30,led,0);
    double volts=0,ohms=0;CHECK(modules[4]->pinAnalog(27,volts,ohms) && volts==3.3 && ohms==46);
    write(4,4,led,0);CHECK(!modules[4]->isOutputEnabled(27) && !modules[4]->pinAnalog(27,volts,ohms));
    write(4,0x70,led,0);CHECK(read(4,0x70,0)==led);write(4,0,led,0);CHECK(modules[4]->isOutputEnabled(27));
    write(0,0x100,0x100,0);commit(0);CHECK(read(0,0x108,0)==0x100);refused([&]{write(0,0x100,0x20,0);});
    write(0,0x20,0x00370809,0);commit(0);modules[0]->onWakeup(2000000);commit(2000000);
    write(0,0x1c,0x310000,2000000);commit(2000000);
    write(8,0x800,0x02009000,2000000);CHECK(!(read(8,0x804,2749999)&0x4000));
    modules[0]->onWakeup(2750000);commit(2750000,false);CHECK(!(read(8,0x804,2750000)&0x4000));
    modules[0]->onWakeup(2750000);commit(2750000);CHECK(read(8,0x804,2750000)==0x4400 && read(8,0x82c,2750000)==9);
    write(8,0x18,8,2750000);write(8,0xc,8,2750000);auto signals=irq->sampleCheckedIrqs(2750000);CHECK(signals.size()==6 && signals.back().line==40 && signals.back().level);
    write(8,8,8,2750000);CHECK(!irq->sampleCheckedIrqs(2750000).back().level);
    write(8,0x800,0x0200d002,2750000);write(8,0x80c,2,2750000);CHECK(irq->sampleCheckedIrqs(2750000).back().level);
    write(8,0x808,2,2750000);CHECK(!irq->sampleCheckedIrqs(2750000).back().level);
    refused([&]{write(8,0x100,1,2750000);});refused([&]{write(8,0x400,1,2750000);});
    clock->stopClock();refused([&]{read(8,0x804,2750000);});
    std::cout<<"SAM USB PROFILE pins=103 modules=9 mux=drive-release IRQ40=level UPLL=timed rollback=kept CPU=4MHz unsupported=refused\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
