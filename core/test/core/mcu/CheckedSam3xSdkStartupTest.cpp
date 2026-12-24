// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedSam3xAdapter.hpp"
#include "mcu/McuComponent.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/sources/FixedVolt.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include "../../../../engine/tests/fixtures/sam3x_sdk_state.h"
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==10);const double factor=std::stod(argv[4]);const uint64_t initial=std::stoull(argv[5]);
    const bool service=std::wstring(argv[6])==L"service",skipReset=std::wstring(argv[9])==L"skip-reset";
    CHECK(service || std::wstring(argv[6])==L"exclusive");CHECK(skipReset || std::wstring(argv[9])==L"normal");
    const uint32_t stateAddress=std::stoul(argv[7],nullptr,0),mainAddress=std::stoul(argv[8],nullptr,0);
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    auto first=mcu::loadCheckedFirmwareFile(file);
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    std::vector<CheckedSam3xAccess> trace;std::exception_ptr failure;
    bool high=false,low=false;uint32_t chip=0,source=0;uint8_t* resultBytes=nullptr;
    uint64_t polls=0;uint32_t lastStatus=UINT32_MAX;components::FixedVolt* voltage=nullptr;
    auto state=[&]{Sam3xSdkState result{};CHECK(resultBytes);std::memcpy(&result,resultBytes,sizeof(result));return result;};
    auto schedule=[&](uint64_t when,std::function<void()> action){session.scheduler().scheduleAt(when,[&,action]{try{action();}catch(...){failure=std::current_exception();session.scheduler().pause();}});};
    auto adapter=makeCheckedSam3xAdapter(first.descriptor,[&](const auto& event){
        // Polls really execute. Retaining status transitions bounds diagnostics
        // without replacing reads, waiting loops or firmware instructions.
        if(!event.write && event.address==0x400e0668){++polls;if(event.value==lastStatus)return;lastStatus=event.value;}
        trace.push_back(event);
        if(event.write && event.address==0x400e1030){
            high=true;schedule(event.atNs+1,[&]{
                CHECK(std::abs(session.nodeVoltageOfPin(chip,"PB27")-3.3*1000/1046)<1e-5);
                if(skipReset)session.scheduler().pause();else CHECK(state().error==0);
            });
            if(!skipReset)schedule(event.atNs+100000,[&]{voltage->setVoltage(3.3);session.scheduler().markDirty(source);});
        }
        if(event.write && event.address==0x400e1034){low=true;schedule(event.atNs+100,[&]{CHECK(session.nodeVoltageOfPin(chip,"PB27")<0.001);session.scheduler().pause();});}
    });
    session.components().registerFactory("sam",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("v",[&](const ComponentParams&){auto v=std::make_unique<components::FixedVolt>(Pin{"p"},0,true);voltage=v.get();return v;});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    chip=session.addComponent("sam",{});source=session.addComponent("v",{});const auto r=session.addComponent("r",{}),g=session.addComponent("g",{});
    session.connectWire(chip,"PB26",source,"p");session.connectWire(chip,"PB27",r,"p");session.connectWire(r,"n",g,"p");
    session.scheduler().setRealTimeRate(factor);if(initial)session.scheduler().runUntil(initial);session.scheduler().pause();session.scheduler().start();
    const unsigned epochs=service?3:1;uint64_t generation=0;
    for(unsigned epoch=0;epoch<epochs;++epoch){
        session.scheduler().submitOwnerTask([&]{high=low=false;polls=0;lastStatus=UINT32_MAX;trace.clear();voltage->setVoltage(0);session.scheduler().markDirty(source);}).get();
        const auto start=session.scheduler().nowNs();auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);
        std::vector<std::weak_ptr<void>> leases;
        for(const auto& map:image.memory){
            leases.push_back(map.owner);
            if(map.access&2)std::memset(map.host,0xa5,map.size);
            if(stateAddress>=map.base && uint64_t(stateAddress)+sizeof(Sam3xSdkState)<=uint64_t(map.base)+map.size)
                resultBytes=static_cast<uint8_t*>(map.host)+(stateAddress-map.base);
            if(skipReset && map.base==0x80000){const uint32_t pc=mainAddress|1;std::memcpy(static_cast<uint8_t*>(map.host)+4,&pc,4);}
        }
        CHECK(state().magic==0xa5a5a5a5 && state().error==0xa5a5a5a5);
        if(service){std::vector<mcu::CheckedMcuLaunch> group;group.push_back({chip,std::move(image)});
            const auto identities=session.loadCheckedMcuFirmwareGroup(std::move(group));CHECK(identities.size()==1 && identities[0].launchGeneration>generation);generation=identities[0].launchGeneration;
        }else CHECK(session.loadCheckedMcuFirmware(chip,std::move(image)).launchGeneration>generation);
        session.scheduler().resume();const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(60);
        while(!session.scheduler().isPaused()){
            if(std::chrono::steady_clock::now()>=end){session.scheduler().submitOwnerTask([&]{std::cerr<<session.mcuComponentForTesting(chip)->qemuLogs();for(const auto& e:trace)std::cerr<<"PENDING "<<e.atNs-start<<' '<<e.address<<' '<<e.value<<' '<<e.write<<'\n';}).get();throw std::runtime_error("SAM SDK startup timed out");}
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if(failure)std::rethrow_exception(failure);
        session.scheduler().submitOwnerTask([&]{
            const auto result=state();CHECK(high && result.magic==SAM3X_SDK_MAGIC);
            std::vector<uint64_t> clocks;uint64_t selectWrite=0,mckWrite=0,period=5250000;
            std::vector<uint64_t> phases;for(unsigned k=0;k<(service && epoch?21u:1u);++k)phases.push_back(start*21000+k);
            for(const auto& e:trace){
                std::cout<<"SDK TRACE "<<epoch<<' '<<e.atNs-start<<' '<<e.hz<<' '<<e.address<<' '<<e.value<<' '<<e.write<<'\n';
                if(e.write && e.address==0x400e0620 && (e.value&(1u<<24)))selectWrite=e.atNs;
                if(e.write && e.address==0x400e0630)mckWrite=e.atNs;
                if(e.address==UINT32_MAX){
                    clocks.push_back(e.hz);const uint64_t due=((e.hz==12000000?selectWrite:mckWrite)+31250)*21000;
                    std::vector<uint64_t> retained;for(const auto phase:phases){const uint64_t units=phase+((due-20999-phase+period-1)/period)*period;if(e.atNs==(units+20999)/21000)retained.push_back(units);}
                    CHECK(!retained.empty());phases=std::move(retained);period=e.hz==12000000?1750000:3500000;
                }
            }
            if(skipReset){CHECK(!low && result.error==1 && result.initialized==0xa5a5a5a5 && result.zero==0xa5a5a5a5 && result.initial_clock==0xa5a5a5a5 && clocks.empty() && !polls);}
            else {
                CHECK(low && !result.error && result.initialized==SAM3X_SDK_INITIALIZED && !result.zero && result.initial_clock==4000000);
                CHECK(result.system_clock==84000000 && result.computed_clock==84000000 && result.vtor==0x80000);
                // SODR followed the initial ISR clear: its masked PB27 edge
                // remains in status alongside the enabled PB26 input edge.
                CHECK(result.pio_irqs==1 && result.pio_status==0x0c000000 && (result.pads&0x0c000000)==0x0c000000 && result.pio_ipsr==28);
                CHECK(result.ticks==3 && result.tick_ipsr==15 && polls>1000 && (clocks==std::vector<uint64_t>{12000000,6000000,84000000}));
            }
            CHECK(session.mcuComponentForTesting(chip)->health()==PluginHealthStatus::Ok && !session.mcuComponentForTesting(chip)->arenaBridge().isOpen());
            std::cout<<"SDK STATE "<<epoch<<' '<<result.initialized<<' '<<result.zero<<' '<<result.initial_clock<<' '<<result.system_clock<<' '<<result.computed_clock<<' '<<result.vtor<<' '<<result.pio_irqs<<' '<<result.pio_status<<' '<<result.pads<<' '<<result.pio_ipsr<<' '<<result.ticks<<' '<<result.tick_ipsr<<' '<<result.error<<" polls="<<polls<<'\n';
        }).get();
        session.stopMcuFirmware(chip);for(const auto& lease:leases)CHECK(lease.expired());resultBytes=nullptr;
    }
    session.stopSimulation();session.shutdown();
    std::cout<<"SAM SDK CORE epochs="<<epochs<<" reset="<<(skipReset?"bypassed-detected":"upstream")<<" RAM=poisoned maps=retired\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
