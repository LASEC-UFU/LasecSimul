// SPDX-License-Identifier: GPL-3.0-or-later
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "mcu/McuComponent.hpp"
#include "mcu/lqemu/CheckedStm32TimerAdapter.hpp"
#include <chrono>
#include <cstring>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
#define CHECK(c) do{if(!(c))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #c);}while(0)
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==5);const bool valid=std::wstring(argv[4])==L"valid";
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(file);
    std::weak_ptr<void> lease;uint8_t* ram=nullptr;for(const auto& map:image.memory)if(map.base==0x20000000){lease=map.owner;ram=static_cast<uint8_t*>(map.host);}CHECK(ram);
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);auto adapter=mcu::lqemu::makeCheckedStm32TimerAdapter(image.descriptor);
    session.components().registerFactory("counter",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    const auto chip=session.addComponent("counter",{});auto& scheduler=session.scheduler();scheduler.setRealTimeRate(0);scheduler.pause();scheduler.start();
    std::vector<mcu::CheckedMcuLaunch> group;group.push_back({chip,std::move(image)});session.loadCheckedMcuFirmwareGroup(std::move(group));
    scheduler.scheduleAt(20000,[&]{scheduler.pause();});scheduler.resume();const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while(!scheduler.isPaused()){CHECK(std::chrono::steady_clock::now()<end);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    std::string log;
    scheduler.submitOwnerTask([&]{auto* component=session.mcuComponentForTesting(chip);log=component->qemuLogs();
        if(valid){uint32_t marker=0;std::memcpy(&marker,ram+4,4);CHECK(component->firmwareRunning() && marker==44);}
        else{
            CHECK(!component->firmwareRunning());const bool clock=std::wstring(argv[4])==L"clock";
            CHECK(log.find(clock?"checked service clock diverged":"checked service binding diverged")!=std::string::npos);
            CHECK(log.find("cycles=1\n")!=std::string::npos);
        }
    }).get();session.stopSimulation();CHECK(lease.expired());session.shutdown();
    CHECK(log.find("quarantined")==std::string::npos && log.find("shutdown failed")==std::string::npos);
    std::cout<<"SERVICE COUNTER passed=1 valid="<<valid<<" stoppedAtFirstUnit="<<!valid<<" leases=retired shutdown=clean\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
