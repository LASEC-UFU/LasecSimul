// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedMcuGroupBoard.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include <fstream>
#include <iostream>
#include <thread>
using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==4);std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);CHECK(input.good());
    const std::vector<uint8_t> descriptor{std::istreambuf_iterator<char>(input),{}};
    std::vector<std::weak_ptr<void>> leases;
    std::array<std::shared_ptr<GroupState>,2> states{std::make_shared<GroupState>(),std::make_shared<GroupState>()};
    unsigned echoes=0;plugins::GlobalPluginCache cache;
    {
        session::SimulationSession session(cache);unsigned made=0;
        for(auto& state:states){state->scheduler=&session.scheduler();state->echoComplete=[&]{if(++echoes==2)session.scheduler().pause();};}
        session.components().registerFactory("group",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::make_unique<GroupAdapter>(states.at(made++)),session.scheduler());});
        std::array<uint32_t,2> chips{session.addComponent("group",{}),session.addComponent("group",{})};
        auto load=[&]{std::vector<mcu::CheckedMcuLaunch> launches;leases.clear();
            for(unsigned i=0;i<2;++i){mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];file.format=mcu::CheckedFirmwareFile::Format::Raw;
                auto image=mcu::loadCheckedFirmwareFile(file);
                for(const auto& region:image.memory)if(region.owner || region.bytes){
                    const auto owner=region.owner?region.owner:std::static_pointer_cast<void>(region.bytes);
                    leases.push_back(owner);
                }launches.push_back({chips[i],std::move(image)});
            }session.loadCheckedMcuFirmwareGroup(std::move(launches));};
        auto start=[&]{echoes=0;session.scheduler().pause();session.scheduler().start();};
        session.scheduler().setRealTimeRate(0);start();std::thread::id owner;
        session.scheduler().submitOwnerTask([&]{owner=std::this_thread::get_id();}).get();
        uint64_t previous=0;
        for(unsigned round=0;round<4;++round){
            if(round)start();CHECK(session.runtimeState().executionActive && session.runtimeState().sessionExecutionId!=previous);
            previous=session.runtimeState().sessionExecutionId;load();
            for(auto chip:chips)CHECK(session.mcuComponentForTesting(chip)->firmwareRunning());
            if(round%2){session.scheduler().resume();const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}}
            session.stopSimulation();
            CHECK(!session.scheduler().isRunning() && session.scheduler().hasOwnerWorker() && session.scheduler().pendingEventCount()==0);
            session.scheduler().submitOwnerTask([&]{CHECK(owner==std::this_thread::get_id());}).get();
            for(auto chip:chips)CHECK(!session.mcuComponentForTesting(chip)->firmwareRunning());
            for(auto& lease:leases)CHECK(lease.expired());
        }
        // Simulate the IPC start/abort sequence while the owner is parked.
        session.beginExecutionIfNeeded();const auto attempted=session.runtimeState().sessionExecutionId;
        session.scheduler().setFailNextStartForTesting(true);bool refused=false;
        try{session.scheduler().start();}catch(const std::runtime_error&){refused=true;session.abortExecutionIfCurrent(attempted);}
        CHECK(refused && !session.runtimeState().executionActive && session.scheduler().hasOwnerWorker() && !session.scheduler().isRunning());
        start();CHECK(session.runtimeState().sessionExecutionId!=attempted);load();
        // No explicit Stop/shutdown: the destructor must retire active native
        // bindings on their owner before member destruction and worker join.
    }
    for(auto& lease:leases)CHECK(lease.expired());
    std::cout<<"Resident Session controls: activeStop=4 startFailure=recovered destructor=activeBindingsRetired leases=retired\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
