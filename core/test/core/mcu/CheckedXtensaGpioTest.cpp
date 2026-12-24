// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/McuComponent.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include "mcu/lqemu/CheckedEsp32InterruptAdapter.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/sources/FixedVolt.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include <chrono>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==7);const double factor=std::stod(argv[4]);const uint64_t initial=std::stoull(argv[5]);const uint32_t gpio=std::stoul(argv[6]);
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto profile=mcu::loadCheckedFirmwareFile(file);
    auto group=std::make_shared<CheckedEsp32InterruptGroup>(profile.descriptor,CheckedEsp32InterruptGroup::Peripherals::InterruptsAndGpio);profile.memory.clear();
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    for(unsigned core=0;core<2;++core)session.components().registerFactory("cpu"+std::to_string(core),[&,core](const ComponentParams&){return std::make_unique<mcu::McuComponent>(makeCheckedEsp32InterruptAdapter(group,core),session.scheduler());});
    std::array<components::FixedVolt*,2> sources{};
    for(unsigned i=0;i<2;++i)session.components().registerFactory("v"+std::to_string(i),[&,i](const ComponentParams&){auto value=std::make_unique<components::FixedVolt>(Pin{"p"},0.0,true);sources[i]=value.get();return value;});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const std::array<uint32_t,2> chips{session.addComponent("cpu0",{}),session.addComponent("cpu1",{})};
    const std::array<uint32_t,2> signals{session.addComponent("v0",{}),session.addComponent("v1",{})};const auto ground=session.addComponent("g",{});
    session.connectWire(chips[0],"GPIO4",signals[0],"p");session.connectWire(chips[0],"GPIO5",signals[1],"p");
    for(const auto pin:{"GPIO21","GPIO33"}){const auto resistor=session.addComponent("r",{});session.connectWire(chips[0],pin,resistor,"p");session.connectWire(resistor,"n",ground,"p");}
    std::array<mcu::McuComponent*,2> cpus{session.mcuComponentForTesting(chips[0]),session.mcuComponentForTesting(chips[1])};CHECK(cpus[0] && cpus[1]);
    unsigned phase=0;bool low0=false,low1=false,pauseQueued=false;
    std::vector<CheckedEsp32InterruptGroup::Access> trace;
    group->observe([&](const auto& event){
        trace.push_back(event);
        if(phase==1 && event.write && event.address==gpio+0x14 && event.value==2)
            session.scheduler().scheduleAt(event.atNs+1,[&]{CHECK(session.nodeVoltageOfPin(chips[0],"GPIO33")>3.0);});
        if(event.write && event.address==gpio+12 && event.value==(1u<<21))low0=true;
        if(event.write && event.address==gpio+0x18 && event.value==2)low1=true;
        if(((phase==0 && low0 && low1) || (phase==1 && low1)) && !pauseQueued){pauseQueued=true;session.scheduler().scheduleAt(event.atNs+20,[&]{session.scheduler().pause();});}
    });
    session.scheduler().setRealTimeRate(factor);if(initial)session.scheduler().runUntil(initial);session.scheduler().pause();session.scheduler().start();
    auto wait=[&]{const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(15);
        while(!session.scheduler().isPaused()){
            if(std::chrono::steady_clock::now()>=until){session.scheduler().submitOwnerTask([&]{std::cerr<<"GPIO timeout phase="<<phase<<" time="<<session.scheduler().nowNs()<<'\n';for(const auto* cpu:cpus)std::cerr<<cpu->qemuLogs();for(const auto& e:trace)std::cerr<<"PENDING "<<e.atNs<<' '<<e.cpu<<' '<<e.write<<' '<<e.address<<' '<<e.value<<'\n';}).get();throw std::runtime_error("GPIO exchange did not complete");}
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    for(unsigned epoch=0;epoch<3;++epoch){
        const uint64_t start=session.scheduler().nowNs();
        session.scheduler().submitOwnerTask([&]{phase=0;low0=low1=pauseQueued=false;trace.clear();for(unsigned i=0;i<2;++i){sources[i]->setVoltage(0);session.scheduler().markDirty(signals[i]);}}).get();
        auto first=mcu::loadCheckedFirmwareFile(file),second=mcu::loadCheckedFirmwareFile(file);second.memory=first.memory;
        std::vector<std::weak_ptr<void>> leases;for(const auto& map:first.memory)leases.emplace_back(map.bytes?std::shared_ptr<void>(map.bytes):map.owner);
        std::vector<mcu::CheckedMcuLaunch> launches;launches.push_back({chips[0],std::move(first)});launches.push_back({chips[1],std::move(second)});
        CHECK(session.loadCheckedMcuFirmwareGroup(std::move(launches)).size()==2);
        session.scheduler().submitOwnerTask([&]{
            session.scheduler().scheduleAt(start+1000,[&]{CHECK(session.nodeVoltageOfPin(chips[0],"GPIO21")>3.0 && session.nodeVoltageOfPin(chips[0],"GPIO33")>3.0);});
            session.scheduler().scheduleAt(start+2000,[&]{sources[0]->setVoltage(3.3);session.scheduler().markDirty(signals[0]);});
        }).get();
        session.scheduler().resume();wait();
        session.scheduler().submitOwnerTask([&]{
            CHECK(low0 && low1);const auto s=group->snapshot();CHECK(s.boundMask==3 && !s.outputs[0] && !s.outputs[1]);
            CHECK(session.nodeVoltageOfPin(chips[0],"GPIO21")<0.1 && session.nodeVoltageOfPin(chips[0],"GPIO33")<0.1);
            unsigned inputReads=0,acks=0;for(const auto& e:trace){
                if(!e.write && e.address==gpio+0x3c && e.atNs>=start+2000 && (e.value&16))++inputReads;
                if(e.write && e.address==gpio+0x4c && e.value==16)++acks;
            }CHECK(inputReads>=2 && acks==1);
        }).get();
        session.stopMcuFirmware(chips[0]);CHECK(!cpus[0]->firmwareRunning() && cpus[1]->firmwareRunning());for(const auto& lease:leases)CHECK(!lease.expired());
        session.scheduler().submitOwnerTask([&]{phase=1;low1=false;pauseQueued=false;CHECK(group->snapshot().boundMask==2);session.scheduler().scheduleAt(session.scheduler().nowNs()+1000,[&]{sources[1]->setVoltage(3.3);session.scheduler().markDirty(signals[1]);});}).get();
        session.scheduler().resume();wait();
        session.scheduler().submitOwnerTask([&]{
            CHECK(low1 && session.nodeVoltageOfPin(chips[0],"GPIO33")<0.1);
            unsigned peerHigh=0,peerLow=0;for(const auto& e:trace){
                if(e.write && e.cpu==1 && e.address==gpio+0x14 && e.value==2)++peerHigh;
                if(e.write && e.cpu==1 && e.address==gpio+0x18 && e.value==2)++peerLow;
                std::cout<<"GPIO TRACE "<<epoch<<' '<<e.atNs-start<<' '<<e.cpu<<' '<<e.write<<' '<<e.address<<' '<<e.value<<' '<<e.outputs[0]<<' '<<e.outputs[1]<<'\n';
            }CHECK(peerHigh==2 && peerLow==2);
        }).get();
        session.stopMcuFirmware(chips[1]);for(const auto& lease:leases)CHECK(lease.expired());
        session.scheduler().submitOwnerTask([&]{CHECK(!group->snapshot().boundMask);}).get();
    }
    session.stopSimulation();for(const auto chip:chips)session.removeComponent(chip);session.shutdown();
    std::cout<<"ESP GPIO CORE model="<<profile.model<<" epochs=3 IRQ=electrical pads=single-owner peerAfterClose=live banks=both leases=retired\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
