// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedMcuTestBoard.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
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
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==11);const double factor=std::stod(argv[4]);const uint64_t origin=std::stoull(argv[5]),hz=std::stoull(argv[6]);
    const uint64_t output=std::stoull(argv[7]),read=std::stoull(argv[8]),echo=std::stoull(argv[9]),nativeDeadline=std::stoull(argv[10]);
    auto edge=[&](uint64_t cycle){return origin+(cycle*1000000000+hz-1)/hz;};
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(file);CHECK(image.entryPoint);
    std::vector<std::weak_ptr<void>> leases;for(const auto& map:image.memory)leases.emplace_back(map.bytes?std::shared_ptr<void>(map.bytes):map.owner);
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    auto state=std::make_shared<DeviceState>();state->scheduler=&session.scheduler();
    session.components().registerFactory("checked",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::make_unique<Adapter>(state),session.scheduler());});
    session.components().registerFactory("v",[](const ComponentParams&){return std::make_unique<components::FixedVolt>(Pin{"p"},3.3,true);});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto chip=session.addComponent("checked",{}),voltage=session.addComponent("v",{}),resistor=session.addComponent("r",{}),ground=session.addComponent("g",{});
    session.connectWire(chip,"IN",voltage,"p");session.connectWire(chip,"OUT",resistor,"p");session.connectWire(resistor,"n",ground,"p");
    auto* component=session.mcuComponentForTesting(chip);CHECK(component);
    session.scheduler().setRealTimeRate(factor);if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
    auto identity=session.loadCheckedMcuFirmware(chip,std::move(image));CHECK(identity.sessionExecutionId && identity.runtimeInstanceId==component->runtimeInstanceId());
    CHECK(component->firmwareRunning() && !component->arenaBridge().isOpen());
    for(const auto& lease:leases)CHECK(!lease.expired());
    session.scheduler().resume();auto timeout=std::chrono::steady_clock::now()+std::chrono::seconds(20);
    while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<timeout);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    session.scheduler().submitOwnerTask([&]{
        CHECK(state->writes==2 && state->reads==1 && state->echo==1 && state->output);
        if(state->writeAt!=edge(output) || state->readAt!=edge(read) || state->echoAt!=edge(echo))
            throw std::runtime_error("edges actual="+std::to_string(state->writeAt)+","+std::to_string(state->readAt)+","+std::to_string(state->echoAt)+" expected="+std::to_string(edge(output))+","+std::to_string(edge(read))+","+std::to_string(edge(echo)));
        CHECK(component->clockNs()==edge(echo)-origin && component->firmwareRunning());
        CHECK(session.nodeVoltageOfPin(chip,"OUT")>3.0 && session.nodeVoltageOfPin(chip,"IN")>3.0);
    }).get();
    session.stopMcuFirmware(chip);CHECK(!component->firmwareRunning());for(const auto& lease:leases)CHECK(lease.expired());
    session.stopSimulation();session.removeComponent(chip);
    std::cout<<"XTENSA FULL CORE hz="<<hz<<" origin="<<origin<<" factor="<<factor<<" write="<<edge(output)<<" read="<<edge(read)<<" echo="<<edge(echo)
        <<" nativeDeadline="<<nativeDeadline<<" pins=3.3V CCOMPARE=wake arena=absent leases=retired\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
