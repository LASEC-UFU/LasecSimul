// SPDX-License-Identifier: GPL-3.0-or-later
// Expected refusal of a real USB-enabled Arduino initialization, not a boot pass.
#include "mcu/lqemu/CheckedSam3xAdapter.hpp"
#include "mcu/McuComponent.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include <array>
#include <chrono>
#include <cstring>
#include <iostream>
#include <thread>
using namespace lasecsimul;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int main(int argc,char** argv){try{
    const bool usb=argc==9 && std::string(argv[8])=="usb";CHECK(argc==8 || usb);
    const double factor=std::stod(argv[4]);const uint64_t origin=std::stoull(argv[5]);
    const uint32_t stateAddress=std::stoul(argv[6],nullptr,0),initializedAddress=std::stoul(argv[7],nullptr,0);
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    auto first=mcu::loadCheckedFirmwareFile(file);plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    auto adapter=mcu::lqemu::makeCheckedSam3xAdapter(first.descriptor);
    session.components().registerFactory("sam-boundary",[&](const registry::ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    const auto chip=session.addComponent("sam-boundary",{});
    session.scheduler().setRealTimeRate(factor);if(origin)session.scheduler().runUntil(origin);
    session.scheduler().pause();session.scheduler().start();uint64_t generation=0;
    for(unsigned epoch=0;epoch<3;++epoch){
        auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);uint8_t* state=nullptr;uint8_t* initialized=nullptr;
        std::vector<std::weak_ptr<void>> leases;
        // A fault can retire Core's mappings before the inspection task runs.
        // Hold the backing allocation explicitly while reading its final bytes.
        std::vector<std::shared_ptr<void>> inspectionLeases;
        for(const auto& map:image.memory){
            leases.push_back(map.owner);if(map.access&2)std::memset(map.host,0xa5,map.size);
            if(stateAddress>=map.base && uint64_t(stateAddress)+64<=uint64_t(map.base)+map.size){state=static_cast<uint8_t*>(map.host)+(stateAddress-map.base);inspectionLeases.push_back(map.owner);}
            if(initializedAddress>=map.base && uint64_t(initializedAddress)+4<=uint64_t(map.base)+map.size){initialized=static_cast<uint8_t*>(map.host)+(initializedAddress-map.base);inspectionLeases.push_back(map.owner);}
        }
        CHECK(state && initialized);const auto start=session.scheduler().nowNs();
        std::vector<mcu::CheckedMcuLaunch> group;group.push_back({chip,std::move(image)});
        const auto identities=session.loadCheckedMcuFirmwareGroup(std::move(group));CHECK(identities.size()==1 && identities[0].launchGeneration>generation);generation=identities[0].launchGeneration;
        session.scheduler().resume();const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(30);bool faulted=false;
        while(!faulted){
            CHECK(std::chrono::steady_clock::now()<end);
            session.scheduler().submitOwnerTask([&]{faulted=session.mcuComponentForTesting(chip)->health()==PluginHealthStatus::Faulted;if(faulted)session.scheduler().pause();}).get();
            if(!faulted)std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        session.scheduler().submitOwnerTask([&]{
            std::array<uint32_t,16> result{};uint32_t marker=0;std::memcpy(result.data(),state,64);std::memcpy(&marker,initialized,4);
            // Reset executed. The legacy descriptor refuses the USB clock;
            // USB descriptor completes constructors and refuses the ADC clock.
            CHECK(marker==0x13579bdf);CHECK(result[0]==(usb?0x43544f52u:0));for(size_t i=1;i<result.size();++i)CHECK(result[i]==0);
            const auto logs=session.mcuComponentForTesting(chip)->qemuLogs();
            const std::string expected=std::string("unsupported SAM register write peripheral=PMC address=0x400e0700 offset=0x100 value=")+(usb?"0x20":"0x100")+" at_ns=";
            const auto where=logs.find(expected);CHECK(where!=std::string::npos);
            const auto at=std::stoull(logs.substr(where+expected.size()));CHECK(at>=start && at-start>=(usb?19000000:18000000) && at-start<(usb?25000000:20000000));
            const auto normalized=expected+std::to_string(at-start);
            std::cout<<"ARDUINO BOUNDARY "<<epoch<<' '<<normalized<<" reset=real state="<<(usb?"constructor":"zero")<<" setup=not-reached\n";
        }).get();
        session.stopMcuFirmware(chip);inspectionLeases.clear();for(const auto& lease:leases)CHECK(lease.expired());
    }
    session.stopSimulation();session.shutdown();std::cout<<"ARDUINO EXPECTED REFUSAL epochs=3 USB=enabled first=PMC-PCER1-"<<(usb?"ID37":"ID40")<<" maps=retired boot=not-accepted\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
