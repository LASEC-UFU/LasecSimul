// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedSam3xAdapter.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/McuComponent.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/sources/FixedVolt.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F>static void refused(F action){bool rejected=false;try{action();}catch(const std::exception&){rejected=true;}CHECK(rejected);}
static void contract(std::span<const uint8_t> descriptor){
    auto adapter=makeCheckedSam3xAdapter(descriptor);auto modules=adapter->createModules();
    CHECK(adapter->pinMap().size()==103 && adapter->memoryRegions().size()==8);
    auto* clock=dynamic_cast<CheckedClockSource*>(adapter.get());auto* input=dynamic_cast<CheckedAcceptedInputs*>(adapter.get());
    auto* irq=dynamic_cast<CheckedIrqSource*>(adapter.get());CHECK(clock && input && irq);
    refused([&]{adapter->createModules();});refused([&]{adapter->buildLaunchArgs("x");});
    refused([&]{modules[0]->readRegister(0x400e0668);});clock->startClock(0);
    auto read=[&](unsigned slot,uint32_t offset,uint64_t at){return dynamic_cast<CheckedTimedModule*>(modules[slot].get())->readCheckedAt(modules[slot]->memStart()+offset,at);};
    auto write=[&](unsigned slot,uint32_t offset,uint32_t value,uint64_t at){modules[slot]->writeRegisterAt(modules[slot]->memStart()+offset,value,at);};
    write(0,0x10,1u<<12,0);auto request=clock->prepareClock(0);CHECK(request && !request->nativeChange);
    clock->finishClock(request->token,false);CHECK(read(0,0x18,0)==0);
    write(0,0x10,1u<<12,1);request=clock->prepareClock(1);CHECK(request);clock->finishClock(request->token,true);CHECK(read(0,0x18,1)==(1u<<12));
    modules[4]->setInputVoltageAt(26,3.3,100);CHECK(!input->acceptInputs(50));CHECK(!(read(4,0x3c,50)&(1u<<26)));
    CHECK(input->acceptInputs(100) && (read(4,0x3c,100)&(1u<<26))); // Future input retained until its timestamp.
    write(4,0x40,1u<<26,100);CHECK(irq->sampleCheckedIrqs(100)[2].level);
    CHECK(read(4,0x4c,100)&(1u<<26));CHECK(!irq->sampleCheckedIrqs(100)[2].level);
    refused([&]{write(4,0x20,1u<<26,100);});refused([&]{write(4,4,1u<<26,100);});
    try{write(4,0x84,1,100);CHECK(false);}catch(const std::runtime_error& error){
        CHECK(std::string(error.what())=="unsupported SAM register write peripheral=PIOB address=0x400e1084 offset=0x84 value=0x1 at_ns=100");
    }
    try{read(4,0xfc,100);CHECK(false);}catch(const std::runtime_error& error){
        CHECK(std::string(error.what())=="unsupported SAM register read peripheral=PIOB address=0x400e10fc offset=0xfc at_ns=100");
    }
    refused([&]{write(1,0,1,100);});refused([&]{write(7,4,0,100);});write(7,4,0x8000,100);write(7,4,0,100);CHECK(read(7,4,100)==0x8000);
    refused([&]{input->acceptInputs(99);});refused([&]{write(0,0x11,0,100);});
    clock->stopClock();refused([&]{read(0,0x68,100);});
    refused([&]{makeCheckedSam3xAdapter({});});
}
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==7);const double factor=std::stod(argv[4]);const uint64_t initial=std::stoull(argv[5]);const bool service=std::wstring(argv[6])==L"service";
    CHECK(service || std::wstring(argv[6])==L"exclusive");
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto first=mcu::loadCheckedFirmwareFile(file);contract(first.descriptor);
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    std::vector<CheckedSam3xAccess> trace;std::exception_ptr failure;bool high=false,low=false;uint32_t chip=0,source=0;
    auto schedule=[&](uint64_t when,std::function<void()> action){session.scheduler().scheduleAt(when,[&,action]{try{action();}catch(...){failure=std::current_exception();session.scheduler().pause();}});};
    components::FixedVolt* voltage=nullptr;
    auto adapter=makeCheckedSam3xAdapter(first.descriptor,[&](const auto& event){
        trace.push_back(event);
        if(event.write && event.address==0x400e1030){high=true;
            schedule(event.atNs+1,[&]{CHECK(std::abs(session.nodeVoltageOfPin(chip,"PB27")-3.3*1000/1046)<1e-5);});
            schedule(event.atNs+100000,[&]{voltage->setVoltage(3.3);session.scheduler().markDirty(source);});
        }
        if(event.write && event.address==0x400e1034){low=true;schedule(event.atNs+1000,[&]{CHECK(session.nodeVoltageOfPin(chip,"PB27")<0.001);session.scheduler().pause();});}
    });
    session.components().registerFactory("sam",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("v",[&](const ComponentParams&){auto v=std::make_unique<components::FixedVolt>(Pin{"p"},0,true);voltage=v.get();return v;});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    chip=session.addComponent("sam",{});source=session.addComponent("v",{});const auto r=session.addComponent("r",{}),g=session.addComponent("g",{});
    session.connectWire(chip,"PB26",source,"p");session.connectWire(chip,"PB27",r,"p");session.connectWire(r,"n",g,"p");
    session.scheduler().setRealTimeRate(factor);if(initial)session.scheduler().runUntil(initial);session.scheduler().pause();session.scheduler().start();
    const unsigned epochs=service?3:1;
    for(unsigned epoch=0;epoch<epochs;++epoch){
        session.scheduler().submitOwnerTask([&]{high=low=false;trace.clear();voltage->setVoltage(0);session.scheduler().markDirty(source);}).get();
        const auto start=session.scheduler().nowNs();auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);
        uint8_t* ram=nullptr;std::vector<std::weak_ptr<void>> leases;
        for(const auto& map:image.memory){if(map.base==0x20070000)ram=static_cast<uint8_t*>(map.host);leases.push_back(map.owner);}CHECK(ram);
        if(service){std::vector<mcu::CheckedMcuLaunch> group;group.push_back({chip,std::move(image)});CHECK(session.loadCheckedMcuFirmwareGroup(std::move(group)).size()==1);}
        else session.loadCheckedMcuFirmware(chip,std::move(image));
        session.scheduler().resume();const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
        while(!session.scheduler().isPaused()){
            if(std::chrono::steady_clock::now()>=deadline){session.scheduler().submitOwnerTask([&]{std::cerr<<session.mcuComponentForTesting(chip)->qemuLogs();for(const auto& e:trace)std::cerr<<"PENDING "<<e.atNs-start<<' '<<e.address<<' '<<e.value<<' '<<e.write<<'\n';}).get();throw std::runtime_error("SAM boot/PIO timed out");}
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if(failure)std::rethrow_exception(failure);
        session.scheduler().submitOwnerTask([&]{
            CHECK(high && low);uint32_t words[4];std::memcpy(words,ram,sizeof(words));
            CHECK(words[0]==5 && words[1]==0x04000000 && (words[2]&0x0c000000)==0x0c000000 && words[3]==28);
            std::vector<uint64_t> clocks;uint64_t selectWrite=0,mckWrite=0,periodUnits=5250000;
            // Service begin rebases whole ps, retaining the old fractional
            // origin. This fixture's 4/12/6/84 MHz rates have denominator LCM
            // 21 in ps. Track every possible retained sub-ps phase, rather
            // than pretending each service epoch resets physical time to zero.
            std::vector<uint64_t> phases;
            for(unsigned k=0;k<(service && epoch?21u:1u);++k)phases.push_back(start*21000+k);
            for(const auto& e:trace){
                std::cout<<"SAM TRACE "<<epoch<<' '<<e.atNs-start<<' '<<e.hz<<' '<<e.address<<' '<<e.value<<' '<<e.write<<'\n';
                if(e.write && e.address==0x400e0620 && (e.value&(1u<<24)))selectWrite=e.atNs;
                if(e.write && e.address==0x400e0630)mckWrite=e.atNs;
                if(e.address==UINT32_MAX){
                    clocks.push_back(e.hz);
                    const uint64_t due=((e.hz==12000000?selectWrite:mckWrite)+31250)*21000;
                    std::vector<uint64_t> retained;
                    for(const auto phase:phases){
                        const uint64_t units=phase+((due-20999-phase+periodUnits-1)/periodUnits)*periodUnits;
                        if(e.atNs==(units+20999)/21000)retained.push_back(units);
                    }
                    CHECK(!retained.empty());phases=std::move(retained);periodUnits=e.hz==12000000?1750000:3500000;
                }
            }
            CHECK((clocks==std::vector<uint64_t>{12000000,6000000,84000000}));
            CHECK(session.mcuComponentForTesting(chip)->health()==PluginHealthStatus::Ok && !session.mcuComponentForTesting(chip)->arenaBridge().isOpen());
        }).get();
        session.stopMcuFirmware(chip);for(const auto& lease:leases)CHECK(lease.expired());
    }
    session.stopSimulation();session.shutdown();
    std::cout<<"SAM PIO CLOCK CORE epochs="<<epochs<<" PMC=5 IRQ12=electrical clocks=12,6,84MHz pins=103 maps=retired\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
