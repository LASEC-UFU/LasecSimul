// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedSam3xAdapter.hpp"
#include "mcu/lqemu/CheckedMcuFactory.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include <iostream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
struct UnavailableTemp {
    std::wstring oldTmp,oldTemp;bool hadTmp=false,hadTemp=false;
    static std::wstring get(const wchar_t* name,bool& present){
        const auto n=GetEnvironmentVariableW(name,nullptr,0);present=n!=0;if(!n)return {};
        std::wstring value(n,L'\0');value.resize(GetEnvironmentVariableW(name,value.data(),n));return value;
    }
    UnavailableTemp(){
        oldTmp=get(L"TMP",hadTmp);oldTemp=get(L"TEMP",hadTemp);
        std::wstring path(32768,L'\0');path.resize(GetTempPathW(DWORD(path.size()),path.data()));
        path+=L"missing-monitor-directory-"+std::to_wstring(GetCurrentProcessId());
        if(GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES)throw std::runtime_error("fault directory unexpectedly exists");
        if(!SetEnvironmentVariableW(L"TMP",path.c_str()) || !SetEnvironmentVariableW(L"TEMP",path.c_str()))throw std::runtime_error("cannot set temporary test environment");
    }
    ~UnavailableTemp(){SetEnvironmentVariableW(L"TMP",hadTmp?oldTmp.c_str():nullptr);SetEnvironmentVariableW(L"TEMP",hadTemp?oldTemp.c_str():nullptr);}
};
#endif
using namespace lasecsimul;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F>void refused(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}CHECK(rejected);}
int main(int argc,char** argv){try{
    CHECK(argc==3);auto adapter=makeCheckedSam3xAdapter(mcu::readCheckedChipDescriptorFile(argv[1]));auto modules=adapter->createModules();
    CHECK(modules.size()==11 && adapter->pinMap().size()==103 && modules[10]->kind()==ModuleKind::Usart);
    const auto info=inspectCheckedMcuProfile(argv[1],"sam3x-pio-clock");
    CHECK(info.serialPorts.size()==1 && info.serialPorts[0].label=="UART0" && info.serialPorts[0].usartIndex==0 && !info.serialPorts[0].canInjectRx);
    CHECK(inspectCheckedMcuProfile(argv[2],"sam3x-pio-clock").serialPorts.empty());
    auto* clock=dynamic_cast<CheckedClockSource*>(adapter.get());auto* irq=dynamic_cast<CheckedIrqSource*>(adapter.get());
    auto* inputs=dynamic_cast<CheckedAcceptedInputs*>(adapter.get());CHECK(clock && irq && inputs);
    auto read=[&](unsigned slot,uint32_t o,uint64_t at){return dynamic_cast<CheckedTimedModule*>(modules[slot].get())->readCheckedAt(modules[slot]->memStart()+o,at);};
    auto write=[&](unsigned slot,uint32_t o,uint32_t v,uint64_t at){modules[slot]->writeRegisterAt(modules[slot]->memStart()+o,v,at);};
    auto commit=[&](uint64_t at,bool success){const auto r=clock->prepareClock(at);CHECK(r && !r->nativeChange);clock->finishClock(r->token,success);};
    auto uartIrq=[&](uint64_t at){const auto v=irq->sampleCheckedIrqs(at);CHECK(v.size()==8 && v.back().line==8);return v.back().level;};
    clock->startClock(123);write(10,4,0x800,123);write(10,0x20,1,123);write(10,0,0x50,123);write(10,8,1,123);
    CHECK(modules[10]->readRegister(0x400e1700)==0); // Core RX_BUSY metadata, outside guest MMIO.
    refused([&]{read(10,0xf00,123);});refused([&]{modules[10]->readRegister(0x400e0814);});
    write(0,0x10,0x100,123);commit(123,false);CHECK(!(read(0,0x18,123)&0x100));
    write(0,0x10,0x100,123);commit(123,true);CHECK(read(0,0x18,123)&0x100);
    write(3,0,0x300,123);write(3,0x10,0x300,123);write(3,0x34,0x300,123);
    CHECK(modules[3]->isOutputEnabled(9) && !modules[3]->outputLevel(9));
    write(3,4,0x300,123);CHECK(modules[3]->isOutputEnabled(9) && modules[3]->outputLevel(9) && !modules[3]->isOutputEnabled(8));
    // B mux leaves the UART receiver unbound; GPIO writes cannot fake RX.
    write(3,0x70,0x300,123);modules[3]->setInputLevelAt(8,true,123);inputs->acceptInputs(123);
    modules[3]->setInputLevelAt(8,false,124);inputs->acceptInputs(124);
    CHECK(modules[10]->nextWakeupDelayNs(124)==QemuModule::kNoWakeup && !uartIrq(124));
    write(3,0x70,0,124);modules[3]->setInputLevelAt(8,true,124);inputs->acceptInputs(124);
    modules[3]->setInputLevelAt(8,false,4000);inputs->acceptInputs(3999);
    CHECK(modules[10]->nextWakeupDelayNs(3999)==QemuModule::kNoWakeup);
    inputs->acceptInputs(4000);CHECK(modules[10]->nextWakeupDelayNs(4000)==1873); // first 8 MCK cycles, live oscillator phase
    CHECK(modules[10]->readRegister(0x400e1700)==1);
    // Real electrical input of 0x55 at 250 kbaud (MCK=4 MHz, CD=1).
    for(unsigned b=0;b<8;++b){const uint64_t at=8000+b*4000;modules[3]->setInputLevelAt(8,((0x55>>b)&1)!=0,at);inputs->acceptInputs(at);}
    modules[3]->setInputLevelAt(8,true,40000);inputs->acceptInputs(40000);
    modules[10]->onWakeup(41872);CHECK(!uartIrq(41872));modules[10]->onWakeup(41873);CHECK(uartIrq(41873));
    uint8_t byte=0xff;CHECK(modules[10]->drainMonitorByte(false,byte) && byte==0x55 && uartIrq(41873));
    CHECK(!modules[10]->drainMonitorByte(false,byte) && byte==0x55 && uartIrq(41873));
    CHECK(read(10,0x18,41873)==0x55 && !uartIrq(41873));
    // TX drives the pad only in peripheral A; PIO reclaim restores its latch.
    write(10,0x1c,0x55,41873);CHECK(!modules[3]->outputLevel(9));
    double volts=1,ohms=0;CHECK(modules[3]->pinAnalog(9,volts,ohms) && volts==0 && ohms==46);
    const auto due=modules[10]->nextWakeupDelayNs(41873);CHECK(due>0);
    write(0,0x14,0x100,41873);commit(41873,false);CHECK(modules[10]->nextWakeupDelayNs(41873)==due);
    write(0,0x14,0x100,41873);commit(41873,true);CHECK(modules[10]->nextWakeupDelayNs(41873)==QemuModule::kNoWakeup);
    write(3,0,0x200,41873);write(3,0x30,0x200,41873);CHECK(modules[3]->outputLevel(9));
    refused([&]{write(10,4,0x4000,41873);});refused([&]{write(10,0x120,1,41873);});
    clock->stopClock();modules[3]->setInputLevelAt(8,true,99999);inputs->acceptInputs(99999);
    CHECK(!modules[10]->drainMonitorByte(true,byte) && modules[10]->nextWakeupDelayNs(99999)==QemuModule::kNoWakeup);
    clock->startClock(100000);CHECK(read(10,4,100000)==0 && read(10,0x20,100000)==0 && !uartIrq(100000));clock->stopClock();
    clock->startClock(200000);write(0,0x10,0x100,200000);commit(200000,true);
    write(10,4,0x800,200000);write(10,0x20,1,200000);write(10,0,64,200000);
    write(10,0x1c,0x55,200000);write(10,0x1c,0xa6,200000);modules[10]->onWakeup(280000);
    CHECK(modules[10]->drainMonitorByte(true,byte) && byte==0x55);
    CHECK(modules[10]->drainMonitorByte(true,byte) && byte==0xa6 && !modules[10]->drainMonitorByte(true,byte));
    write(10,0x1c,0x80,280000);write(0,0x14,0x100,320000);commit(320000,false);
    CHECK(!modules[10]->drainMonitorByte(true,byte));modules[10]->onWakeup(320000);
    CHECK(modules[10]->drainMonitorByte(true,byte) && byte==0x80);
    refused([&]{modules[10]->injectRxBytes(&byte,1);});
    uint64_t at=320000;
    for(unsigned i=0;i<65537;++i){write(10,0x1c,i&255,at);at+=40000;modules[10]->onWakeup(at);}
    CHECK(!modules[10]->monitorDroppedCount(true) && !modules[10]->monitorDroppedCount(false));
    for(unsigned i=0;i<65537;++i)CHECK(modules[10]->drainMonitorByte(true,byte) && byte==(i&255));
    CHECK(!modules[10]->drainMonitorByte(true,byte));
    clock->stopClock();clock->startClock(at+1);CHECK(!modules[10]->monitorDroppedCount(true) && !modules[10]->drainMonitorByte(true,byte));clock->stopClock();
    // RX observations must also survive an unread RHR and its hardware OVRE.
    at+=1000;clock->startClock(at);write(0,0x10,0x100,at);commit(at,true);
    write(10,4,0x800,at);write(10,0x20,1,at);write(10,0,16,at);write(3,4,0x100,at);
    modules[3]->setInputLevelAt(8,true,at);inputs->acceptInputs(at);
    for(unsigned i=0;i<16385;++i){
        modules[3]->setInputLevelAt(8,false,at);inputs->acceptInputs(at);
        for(unsigned b=0;b<8;++b){const auto edge=at+(b+1)*4000;modules[3]->setInputLevelAt(8,((i>>b)&1)!=0,edge);inputs->acceptInputs(edge);}
        modules[3]->setInputLevelAt(8,true,at+36000);inputs->acceptInputs(at+36000);at+=40000;inputs->acceptInputs(at);
    }
    const auto receiveStatus=read(10,0x14,at);CHECK((receiveStatus&0x21)==0x21);
    modules[10]->beginMonitorDrain(false);
    for(unsigned i=0;i<16385;++i)CHECK(modules[10]->drainMonitorByte(false,byte) && byte==(i&255));
    modules[10]->endMonitorDrain(false,false);CHECK(read(10,0x14,at)==receiveStatus);
    modules[10]->beginMonitorDrain(false);
    for(unsigned i=0;i<16385;++i)CHECK(modules[10]->drainMonitorByte(false,byte) && byte==(i&255));
    modules[10]->endMonitorDrain(false,true);CHECK(read(10,0x18,at)==0 && !modules[10]->monitorDroppedCount(false));
    clock->stopClock();at+=1000;clock->startClock(at);write(0,0x10,0x100,at);commit(at,true);
    write(10,4,0x800,at);write(10,0x20,1,at);write(10,0,64,at);
    for(unsigned i=0;i<8192;++i){write(10,0x1c,i&255,at);at+=40000;modules[10]->onWakeup(at);}
    write(10,0x1c,0x80,at);const auto originalDeadline=modules[10]->nextWakeupDelayNs(at);
#ifdef _WIN32
    {
        UnavailableTemp failure;bool refusedStorage=false;
        try{modules[10]->onWakeup(at+40000);}catch(const std::exception& error){refusedStorage=std::string(error.what()).find("monitor storage create failed")!=std::string::npos;}
        CHECK(refusedStorage && modules[10]->nextWakeupDelayNs(at)==originalDeadline && !(read(10,0x14,at)&0x200));
    }
#endif
    modules[10]->onWakeup(at+40000);
    for(unsigned i=0;i<8192;++i)CHECK(modules[10]->drainMonitorByte(true,byte) && byte==(i&255));
    CHECK(modules[10]->drainMonitorByte(true,byte) && byte==0x80 && !modules[10]->drainMonitorByte(true,byte));clock->stopClock();
    auto old=makeCheckedSam3xAdapter(mcu::readCheckedChipDescriptorFile(argv[2]));auto oldModules=old->createModules();CHECK(oldModules.size()==10);
    auto* oldClock=dynamic_cast<CheckedClockSource*>(old.get());oldClock->startClock(0);
    refused([&]{oldModules[0]->writeRegisterAt(0x400e0610,0x100,0);});oldClock->stopClock();
    std::cout<<"SAM UART PROFILE pins=103 modules=11 IRQ8=level mux=A B=unbound future-input=held clock-rollback=kept restart=reset legacy=strict monitor=completed-only bulk=two rollback=not-published spoolTX=65537 spoolRX=16385 dropped=0 storage-failure=staged injection=refused\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
