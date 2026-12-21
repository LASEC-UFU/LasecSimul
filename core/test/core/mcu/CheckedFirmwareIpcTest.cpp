// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedMcuTestBoard.hpp"
#include "app/CoreApplication.hpp"
#include "ipc/Protocol.hpp"
#include "components/sources/FixedVolt.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include <nlohmann/json.hpp>
#include <iostream>
#include <thread>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==7);const uint64_t hz=std::stoull(argv[5]);
        const std::string format=std::filesystem::path(argv[6]).string();
        const auto utf8=[](const wchar_t* path){const auto bytes=std::filesystem::path(path).u8string();return std::string(bytes.begin(),bytes.end());};
        const auto pipe="lqemu-file-ipc-"+std::to_string(GetCurrentProcessId());
        app::CoreApplication application({pipe});auto& session=application.sessionForTesting();
        auto state=std::make_shared<DeviceState>();state->scheduler=&session.scheduler();
        session.components().registerFactory("checked",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::make_unique<Adapter>(state),session.scheduler());});
        session.components().registerFactory("v",[](const ComponentParams&){return std::make_unique<components::FixedVolt>(Pin{"p"},3.3,true);});
        session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
        session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
        auto chip=session.addComponent("checked",{}),v=session.addComponent("v",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
        session.connectWire(chip,"IN",v,"p");session.connectWire(chip,"OUT",r,"p");session.connectWire(r,"n",g,"p");
        session.scheduler().setRealTimeRate(std::stod(argv[4]));session.scheduler().pause();session.scheduler().start();
        HANDLE connection=INVALID_HANDLE_VALUE;int serverResult=-1;
        std::thread server([&]{serverResult=application.run();});
        try{
            const std::string path="\\\\.\\pipe\\"+pipe;
            for(unsigned i=0;i<100 && connection==INVALID_HANDLE_VALUE;++i){connection=CreateFileA(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);if(connection==INVALID_HANDLE_VALUE)Sleep(10);}
            CHECK(connection!=INVALID_HANDLE_VALUE);unsigned seq=0;
            auto request=[&](const std::string& type,nlohmann::json payload){
                const std::string id=std::to_string(++seq);
                const std::string text=nlohmann::json{{"id",id},{"type",type},{"payload",payload},{"protocolVersion",ipc::PROTOCOL_VERSION}}.dump()+"\n";
                DWORD written=0;CHECK(WriteFile(connection,text.data(),static_cast<DWORD>(text.size()),&written,nullptr) && written==text.size());
                for(;;){std::string line;char c;DWORD count;
                    while(ReadFile(connection,&c,1,&count,nullptr) && count){if(c=='\n')break;line+=c;}
                    CHECK(!line.empty());auto response=nlohmann::json::parse(line);
                    if(response.value("id",std::string{})==id)return response;
                }
            };
            CHECK(request("hello",{{"clientVersion","0.1.0"}}).value("ok",false));
            nlohmann::json payload{{"instanceId",std::to_string(chip)},{"backend","lqemu"},{"cpuLibrary",utf8(argv[1])},
                {"chipDescriptor",utf8(argv[2])},{"firmwarePath",utf8(argv[3])},{"firmwareFormat",format}};
            unsigned refused=0;
            for(const auto& bad:nlohmann::json::array({nlohmann::json{{"backend","unknown"}},nlohmann::json{{"gdbPort",12345}},
                    nlohmann::json{{"firmwareFormat","uf2"}},nlohmann::json{{"rawBase",-1}},nlohmann::json{{"rawBase","0x100000000"}},nlohmann::json{{"rawBase","123junk"}}})){
                auto invalid=payload;invalid.update(bad);CHECK(!request("loadMcuFirmware",invalid).value("ok",true));++refused;
            }
            CHECK(!session.mcuComponentForTesting(chip)->firmwareRunning());
            auto loaded=request("loadMcuFirmware",payload);CHECK(loaded.value("ok",false));
            CHECK(loaded["payload"]["backend"]=="lqemu" && loaded["payload"]["debug"]==false);
            CHECK(std::stoull(loaded["payload"]["runtimeIdentity"]["sessionExecutionId"].get<std::string>())>0);
            session.scheduler().resume();const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
            while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);Sleep(1);}
            session.scheduler().submitOwnerTask([&]{
                CHECK(state->reads==1 && state->writes==2 && state->echo==1);
                CHECK(state->writeAt==(3*1000000000ULL+hz-1)/hz && state->readAt==(4*1000000000ULL+hz-1)/hz && state->echoAt==(5*1000000000ULL+hz-1)/hz);
                CHECK(session.nodeVoltageOfPin(chip,"OUT")>3.0 && !session.mcuComponentForTesting(chip)->arenaBridge().isOpen());
            }).get();
            CHECK(request("stopMcuFirmware",{{"instanceId",std::to_string(chip)}}).value("ok",false));
            CHECK(!session.mcuComponentForTesting(chip)->firmwareRunning());
            CHECK(request("shutdown",nlohmann::json::object()).value("ok",false));
            CloseHandle(connection);connection=INVALID_HANDLE_VALUE;server.join();CHECK(serverResult==0);
            std::cout<<"Checked firmware IPC: format="<<format<<" hz="<<hz<<" refused="<<refused<<" loaded=1 identity=1 gpio=1 arena=absent stopped=1\n";
        }catch(...){if(connection!=INVALID_HANDLE_VALUE)CloseHandle(connection);if(server.joinable())server.join();throw;}
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
