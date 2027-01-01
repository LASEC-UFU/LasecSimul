// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2
#endif
#include "CheckedMcuGroupBoard.hpp"
#include "app/CoreApplication.hpp"
#include "ipc/Protocol.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include <nlohmann/json.hpp>
#include <windows.h>
#include <psapi.h>
#include <fstream>
#include <iostream>
#include <thread>
using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
static void put32(std::vector<uint8_t>& b,size_t p,uint32_t n){for(unsigned i=0;i<4;++i)b.at(p+i)=static_cast<uint8_t>(n>>(8*i));}
static std::string utf8(const wchar_t* text){auto value=std::filesystem::path(text).u8string();return {value.begin(),value.end()};}
int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==6 || argc==7 || argc==8);const bool clockRefused=argc==7 && std::wstring(argv[6])==L"--clock-refused";
        const bool restart=argc==8 && std::wstring(argv[6])==L"--cycles";
        CHECK(argc==6 || clockRefused || restart);const unsigned rounds=restart?std::stoul(argv[7]):3;
        CHECK(rounds && rounds<=1000);const uint64_t hz=std::stoull(argv[5]);
        const auto pipe="lqemu-group-"+std::to_string(GetCurrentProcessId());
        app::CoreApplication application({pipe});auto& session=application.sessionForTesting();
        std::array<std::shared_ptr<GroupState>,2> states{std::make_shared<GroupState>(),std::make_shared<GroupState>()};unsigned made=0,echoes=0;
        for(auto& state:states){state->scheduler=&session.scheduler();state->echoComplete=[&]{if(++echoes==2)session.scheduler().pause();};}
        session.components().registerFactory("checked-group",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::make_unique<GroupAdapter>(states.at(made++)),session.scheduler());});
        session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
        session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
        std::array<uint32_t,2> chips{session.addComponent("checked-group",{}),session.addComponent("checked-group",{})};
        for(unsigned i=0;i<2;++i){const auto r=session.addComponent("r",{}),g=session.addComponent("g",{});
            session.connectWire(chips[i],"OUT",chips[1-i],"IN");session.connectWire(chips[i],"OUT",r,"p");session.connectWire(r,"n",g,"p");}
        std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);CHECK(input.good());
        const std::vector<uint8_t> descriptor{std::istreambuf_iterator<char>(input),{}};
        std::array<std::weak_ptr<void>,4> leases;
        auto launches=[&]{std::vector<mcu::CheckedMcuLaunch> result;
            for(unsigned i=0;i<2;++i){
                mcu::CheckedFirmware image;image.library=argv[1];image.model="cortex-m4f";image.descriptor=descriptor;
                auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
                put32(*flash,0,0x2001f000);put32(*flash,4,0x101);put32(*flash,0x118,0x40000000);
                const uint8_t code[]={1,0x20,5,0x49,8,0x60,0x4a,0x68,0x8a,0x60,0x30,0xbf};
                std::copy(std::begin(code),std::end(code),flash->begin()+0x100);
                leases[2*i]=flash;leases[2*i+1]=ram;image.memory={{0,flash,5},{0x20000000,ram,7}};result.push_back({chips[i],std::move(image)});
            }return result;};
        session.scheduler().setRealTimeRate(std::stod(argv[4]));session.scheduler().pause();session.scheduler().start();
        std::thread::id owner;session.scheduler().submitOwnerTask([&]{owner=std::this_thread::get_id();}).get();
        unsigned refused=0;
        auto reject=[&](auto action){bool failed=false;try{action();}catch(const std::exception&){failed=true;}CHECK(failed);++refused;};
        reject([&]{auto group=launches();group[1].componentIndex=chips[0];session.loadCheckedMcuFirmwareGroup(std::move(group));});
        reject([&]{auto group=launches();group[1].componentIndex=UINT32_MAX;session.loadCheckedMcuFirmwareGroup(std::move(group));});
        reject([&]{auto group=launches();group[1].image.model="wrong-model";session.loadCheckedMcuFirmwareGroup(std::move(group));});
        if(clockRefused){
            bool unsupported=false;
            try{session.loadCheckedMcuFirmwareGroup(launches());}catch(const std::exception& error){unsupported=std::string(error.what()).find("service epoch needs unbound rational cores")!=std::string::npos;}
            CHECK(unsupported);
            // A completed future may precede destruction of its owner task's
            // captures. Drain another task before checking cold image leases.
            session.scheduler().submitOwnerTask([]{}).get();
            for(const auto& lease:leases)CHECK(lease.expired());
            session.stopSimulation();CHECK(!session.scheduler().isRunning());
            std::cout<<"Checked MCU group: rationalCapability=refused terminalClosed=1 guestInstructions=0 leases=retired\n";return 0;
        }
        HANDLE connection=INVALID_HANDLE_VALUE;int serverResult=-1;std::thread server([&]{serverResult=application.run();});
        try{
            const auto path="\\\\.\\pipe\\"+pipe;
            for(unsigned i=0;i<100 && connection==INVALID_HANDLE_VALUE;++i){connection=CreateFileA(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);if(connection==INVALID_HANDLE_VALUE)Sleep(10);}
            CHECK(connection!=INVALID_HANDLE_VALUE);unsigned sequence=0;
            auto request=[&](const std::string& type,nlohmann::json payload){
                const auto id=std::to_string(++sequence),text=nlohmann::json{{"id",id},{"type",type},{"payload",payload},{"protocolVersion",ipc::PROTOCOL_VERSION}}.dump()+"\n";
                DWORD written=0;CHECK(WriteFile(connection,text.data(),static_cast<DWORD>(text.size()),&written,nullptr) && written==text.size());
                for(;;){std::string line;char c;DWORD count;while(ReadFile(connection,&c,1,&count,nullptr) && count){if(c=='\n')break;line+=c;}
                    CHECK(!line.empty());auto response=nlohmann::json::parse(line);if(response.value("id",std::string{})==id)return response;}
            };
            CHECK(request("hello",{{"clientVersion","0.1.0"}}).value("ok",false));
            auto entries=nlohmann::json::array();for(auto chip:chips)entries.push_back({{"instanceId",std::to_string(chip)},
                {"cpuLibrary",utf8(argv[1])},{"chipDescriptor",utf8(argv[2])},{"firmwarePath",utf8(argv[3])},{"firmwareFormat","bin"}});
            const nlohmann::json payload{{"backend","lqemu-service"},{"instances",entries}};
            for(const auto& invalid:nlohmann::json::array({nlohmann::json{{"backend","unknown"}},nlohmann::json{{"gdbPort",1}},nlohmann::json{{"instances",nlohmann::json::array()}}})){
                auto bad=payload;bad.update(invalid);CHECK(!request("loadMcuFirmwareGroup",bad).value("ok",true));++refused;}
            for(const auto& badId:{"-1","0junk","4294967296"}){auto bad=payload;bad["instances"][1]["instanceId"]=badId;CHECK(!request("loadMcuFirmwareGroup",bad).value("ok",true));++refused;}
            // Force native refusal after core 0 has opened: the second image
            // occupies its board's MMIO range. Neither guest may execute.
            reject([&]{auto group=launches();group[1].image.memory.push_back({0x40000000,std::make_shared<std::vector<uint8_t>>(4096),3});session.loadCheckedMcuFirmwareGroup(std::move(group));});
            for(unsigned i=0;i<2;++i){CHECK(!session.mcuComponentForTesting(chips[i])->firmwareRunning());CHECK(states[i]->reads==0 && states[i]->writes==0);}
            // The future can become ready before its owner-task closure is
            // destroyed. Drain a later owner task before checking its image
            // leases, matching the cleanup assertion below.
            session.scheduler().submitOwnerTask([]{}).get();
            for(const auto& lease:leases)CHECK(lease.expired());
            uint64_t generation=0,previousExecution=0,warmPrivate=0,lastPrivate=0;
            for(unsigned round=0;round<rounds;++round){
                const auto origin=session.scheduler().nowNs();echoes=0;
                const auto execution=session.runtimeState().sessionExecutionId;
                if(restart && round)CHECK(execution && execution!=previousExecution && origin==0);
                previousExecution=execution;
                if(round==1){const auto loaded=request("loadMcuFirmwareGroup",payload);CHECK(loaded.value("ok",false));
                    CHECK(loaded["payload"]["instances"].size()==2);const auto next=std::stoull(loaded["payload"]["instances"][0]["runtimeIdentity"]["launchGeneration"].get<std::string>());CHECK(next>generation);generation=next;
                }else {const auto ids=session.loadCheckedMcuFirmwareGroup(launches());CHECK(ids.size()==2 && ids[0].launchGeneration>generation);generation=ids[0].launchGeneration;CHECK(ids[0].sessionExecutionId==ids[1].sessionExecutionId && ids[0].runtimeInstanceId!=ids[1].runtimeInstanceId);}
                const auto activeLeases=leases;
                reject([&]{session.loadCheckedMcuFirmwareGroup(launches());});
                session.scheduler().resume();const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
                while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);Sleep(1);}
                session.scheduler().submitOwnerTask([&]{
                    CHECK(std::this_thread::get_id()==owner);
                    const uint64_t phase=(round*5*1000000000000ULL)%hz;
                    auto edge=[&](uint64_t cycles){return origin+(cycles*1000000000000ULL+phase+hz*1000-1)/(hz*1000);};
                    CHECK(echoes==2);for(unsigned i=0;i<2;++i){const auto& state=states[i];CHECK(state->reads==round+1 && state->writes==2*(round+1) && state->echo==1);
                        CHECK(state->writeAt==edge(3) && state->readAt==edge(4) && state->echoAt==edge(5));
                        CHECK(session.nodeVoltageOfPin(chips[i],"IN")>3.0 && !session.mcuComponentForTesting(chips[i])->arenaBridge().isOpen());}
                }).get();
                session.stopMcuFirmware(chips[0]);CHECK(session.mcuComponentForTesting(chips[1])->firmwareRunning());session.stopMcuFirmware(chips[1]);
                for(const auto& lease:activeLeases)CHECK(lease.expired());
                if(restart){
                    CHECK(request("stop",nlohmann::json::object()).value("ok",false));
                    CHECK(!session.scheduler().isRunning() && session.scheduler().hasOwnerWorker() && session.scheduler().nowNs()==0 && session.scheduler().pendingEventCount()==0);
                    session.scheduler().submitOwnerTask([&]{CHECK(std::this_thread::get_id()==owner && !session.runtimeState().executionActive);}).get();
                    reject([&]{session.loadCheckedMcuFirmwareGroup(launches());});
                    // Exercise stopped-graph commands on the resident owner.
                    if(round<3 && round+1<rounds){const auto extra=session.addComponent("r",{});session.removeComponent(extra);}
                    PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof(memory);
                    CHECK(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory)));
                    lastPrivate=memory.PrivateUsage;if(round+1==std::min(rounds,100u))warmPrivate=lastPrivate;
                    if((round+1)%100==0 || round+1==rounds)std::cout<<"residentMemory round="<<round+1<<" privateBytes="<<lastPrivate<<" workingSet="<<memory.WorkingSetSize<<'\n';
                    if(round+1<rounds){CHECK(request("start",{{"startPaused",true}}).value("ok",false));CHECK(session.scheduler().isRunning() && session.scheduler().isPaused());}
                }
            }
            CHECK(request("shutdown",nlohmann::json::object()).value("ok",false));CloseHandle(connection);connection=INVALID_HANDLE_VALUE;server.join();CHECK(serverResult==0);
            CHECK(!session.scheduler().isRunning() && !session.scheduler().hasOwnerWorker());
            if(restart)std::cout<<"residentSummary executions="<<rounds<<" worker=stable identities=fresh localOrigin=zero privateAfterWarmup="<<warmPrivate<<" privateAtEnd="<<lastPrivate<<" terminalOwner=joined\n";
            std::cout<<"Checked MCU group: rounds="<<rounds<<" cores=2 hz="<<hz<<" factor="<<std::stod(argv[4])<<" refused="<<refused<<" electricalEcho=1 ipc=1 generations=advanced leases=retired arena=absent\n";
        }catch(...){if(connection!=INVALID_HANDLE_VALUE)CloseHandle(connection);if(server.joinable())server.join();throw;}
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
