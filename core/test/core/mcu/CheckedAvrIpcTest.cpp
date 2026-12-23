// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/CoreApplication.hpp"
#include "ipc/Protocol.hpp"
#include "mcu/McuComponent.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <algorithm>
#include <iostream>
#include <thread>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
using namespace lasecsimul;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int main(int argc,char** argv){
    try{
        // External TypeScript integration clients use the same CoreApplication
        // and complete common Core graph, with no custom component factories.
        if(argc==3 && std::string(argv[1])=="--pipe"){
            app::CoreApplication host({argv[2]});return host.run();
        }
        CHECK(argc==5);const std::string rate=argv[4];const auto pipe="avr-create-ipc-"+std::to_string(GetCurrentProcessId());
        app::CoreApplication app({pipe});auto& session=app.sessionForTesting();int serverResult=-1;HANDLE connection=INVALID_HANDLE_VALUE;
        std::thread server([&]{serverResult=app.run();});
        try{
            const auto name="\\\\.\\pipe\\"+pipe;
            for(unsigned attempt=0;attempt<100 && connection==INVALID_HANDLE_VALUE;++attempt){connection=CreateFileA(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);if(connection==INVALID_HANDLE_VALUE)Sleep(10);}
            CHECK(connection!=INVALID_HANDLE_VALUE);unsigned seq=0;
            auto request=[&](const std::string& type,nlohmann::json payload){
                const auto id=std::to_string(++seq),text=nlohmann::json{{"id",id},{"type",type},{"payload",payload},{"protocolVersion",ipc::PROTOCOL_VERSION}}.dump()+"\n";
                DWORD written=0;CHECK(WriteFile(connection,text.data(),DWORD(text.size()),&written,nullptr) && written==text.size());
                for(;;){std::string line;char c;DWORD count=0;while(ReadFile(connection,&c,1,&count,nullptr) && count){if(c=='\n')break;line+=c;}
                    CHECK(!line.empty());auto response=nlohmann::json::parse(line);if(response.value("id",std::string{})==id)return response;}
            };
            auto ok=[&](const std::string& type,nlohmann::json payload){auto result=request(type,std::move(payload));if(!result.value("ok",false))throw std::runtime_error(type+": "+result.value("error",std::string{}));return result["payload"];};
            ok("hello",{{"clientVersion","0.1.0"}});
            CHECK(ok("getExecutionIdentity",nlohmann::json::object()).at("sessionExecutionId")=="0");
            const auto profile=ok("inspectCheckedMcu",{{"profile","avr-gpio"},{"chipDescriptor",argv[2]}});
            const bool is328=profile.at("model")=="atmega328p";
            CHECK(profile.at("model")=="atmega328p" || profile.at("model")=="atmega32u4");
            CHECK(profile.at("pinIds").size()==(is328?23:26));
            CHECK(std::find(profile.at("pinIds").begin(),profile.at("pinIds").end(),"PB5")!=profile.at("pinIds").end());
            CHECK(!request("inspectCheckedMcu",{{"profile","other"},{"chipDescriptor",argv[2]}}).value("ok",true));
            CHECK(!request("inspectCheckedMcu",{{"profile","avr-gpio"},{"chipDescriptor",argv[3]}}).value("ok",true));
            CHECK(!request("inspectCheckedMcu",{{"profile","avr-gpio"},{"chipDescriptor",argv[2]},{"cpuLibrary",argv[1]}}).value("ok",true));
            CHECK(!GetModuleHandleA(argv[1]) && session.scheduler().nowNs()==0);
            nlohmann::json creation{{"typeId","mcu.checked"},{"checkedMcu",{{"profile","avr-gpio"},{"chipDescriptor",argv[2]}}},
                {"pins",nlohmann::json::array({{{"id","PB0"},{"x",0},{"y",0}},{{"id","PB5"},{"x",10},{"y",0}}})}};
            unsigned refused=0;
            for(const auto& patch:nlohmann::json::array({
                nlohmann::json{{"checkedMcu",{{"profile","unknown"},{"chipDescriptor",argv[2]}}}},
                nlohmann::json{{"checkedMcu",{{"profile","avr-gpio"},{"chipDescriptor","missing.lqchip"}}}},
                nlohmann::json{{"checkedMcu",{{"profile","avr-gpio"},{"chipDescriptor",argv[3]}}}},
                nlohmann::json{{"checkedMcu",{{"profile","avr-gpio"},{"chipDescriptor",argv[2]},{"cpuLibrary",argv[1]}}}},
                nlohmann::json{{"checkedMcu","avr-gpio"}},nlohmann::json{{"checkedMcu",nlohmann::json::object()}},
                nlohmann::json{{"typeId","passive.resistor"}},
                nlohmann::json{{"pins",nlohmann::json::array({{{"id","D13"}}})}},
                nlohmann::json{{"pins",nlohmann::json::array({{{"id","PB0"}},{{"id","PB0"}}})}}
            })){auto invalid=creation;invalid.update(patch);CHECK(!request("addComponent",invalid).value("ok",true));++refused;}
            auto absent=creation;absent.erase("checkedMcu");CHECK(!request("addComponent",absent).value("ok",true));++refused;
            CHECK(!GetModuleHandleA(argv[1]));
            const auto chip=ok("addComponent",creation).at("instanceId").get<std::string>();CHECK(chip=="0");
            const auto source=ok("addComponent",{{"typeId","sources.fixed_volt"},{"properties",{{"voltage",5.0},{"out",true}}}}).at("instanceId").get<std::string>();
            const auto resistor=ok("addComponent",{{"typeId","passive.resistor"},{"properties",{{"resistance",1000.0}}}}).at("instanceId").get<std::string>();
            const auto ground=ok("addComponent",{{"typeId","other.ground"}}).at("instanceId").get<std::string>();
            auto wire=[&](const std::string& a,const std::string& pa,const std::string& b,const std::string& pb){ok("connectWire",{{"from",{{"componentId",a},{"pinId",pa}}},{"to",{{"componentId",b},{"pinId",pb}}}});};
            wire(chip,"PB0",source,"out");wire(chip,"PB5",resistor,"p1");wire(resistor,"p2",ground,"pin");
            CHECK(!session.mcuComponentForTesting(0)->firmwareRunning() && !GetModuleHandleA(argv[1]));
            uint64_t generation=0,execution=0,instance=0;
            for(unsigned epoch=0;epoch<2;++epoch){
                ok("setSimulationConfig",{{"realTimeRate",rate=="switch"?1:std::stod(rate)}});ok("start",{{"startPaused",true}});
                const auto activeId=ok("getExecutionIdentity",nlohmann::json::object()).at("sessionExecutionId").get<std::string>();
                CHECK(activeId!="0" && session.scheduler().nowNs()==0 && session.scheduler().isPaused());
                std::vector<unsigned> edges;std::exception_ptr failure;
                for(unsigned cycle:{3u,10u,15u})session.scheduler().scheduleAt((cycle*1000000000ULL+15999999)/16000000+1,[&,cycle]{try{
                    const double v=session.nodeVoltageOfPin(0,"PB5");CHECK(cycle==10?std::abs(v)<1e-6:std::abs(v-5.0*1000/1040)<1e-5);edges.push_back(cycle);
                }catch(...){failure=std::current_exception();session.scheduler().pause();}});
                session.scheduler().scheduleAt(1500,[&]{session.scheduler().pause();});
                if(rate=="switch"){session.scheduler().scheduleAt(100,[&]{session.scheduler().setRealTimeRate(3);});session.scheduler().scheduleAt(900,[&]{session.scheduler().setRealTimeRate(0);});}
                CHECK(!request("addComponent",creation).value("ok",true));
                const auto loaded=ok("loadMcuFirmware",{{"instanceId",chip},{"backend","lqemu"},{"cpuLibrary",argv[1]},{"chipDescriptor",argv[2]},
                    {"firmwarePath",argv[3]},{"firmwareFormat","elf"},{"gdbPort",0}});
                CHECK(loaded["backend"]=="lqemu");const auto identity=loaded.at("runtimeIdentity");
                CHECK(identity.at("sessionExecutionId")==activeId && session.scheduler().nowNs()==0);
                const auto nextGeneration=std::stoull(identity.at("launchGeneration").get<std::string>()),nextExecution=std::stoull(identity.at("sessionExecutionId").get<std::string>());
                const auto nextInstance=std::stoull(identity.at("runtimeInstanceId").get<std::string>());
                CHECK(nextGeneration>generation && nextExecution && nextExecution!=execution && nextInstance && (!instance || nextInstance==instance));
                generation=nextGeneration;execution=nextExecution;instance=nextInstance;
                ok("resume",nlohmann::json::object());const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);
                while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);Sleep(1);}if(failure)std::rethrow_exception(failure);
                CHECK((edges==std::vector<unsigned>{3,10,15}));CHECK(session.mcuComponentForTesting(0)->firmwareRunning() && !session.mcuComponentForTesting(0)->arenaBridge().isOpen());
                // pause() is lock-free; its flag precedes the owner's rest
                // callback. IPC telemetry deliberately reads an asynchronous
                // snapshot without waiting for the solver. Require eventual
                // publication of the last accepted voltage, with no time advance.
                const auto publicationDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(1);
                for(;;){
                    const auto voltages=ok("getNodeVoltages",{{"probes",nlohmann::json::array({{{"key","out"},{"instanceId",chip},{"pinId","PB5"}}})}});
                    if(std::abs(voltages.at("values").at("out").get<double>()-5.0*1000/1040)<1e-5)break;
                    CHECK(std::chrono::steady_clock::now()<publicationDeadline);Sleep(1);
                }
                CHECK(session.scheduler().isPaused() && session.scheduler().nowNs()==1500);
                CHECK(ok("getExecutionIdentity",nlohmann::json::object()).at("sessionExecutionId")==activeId);
                ok("stop",nlohmann::json::object());CHECK(!session.mcuComponentForTesting(0)->firmwareRunning() && !GetModuleHandleA(argv[1]));
                CHECK(ok("getExecutionIdentity",nlohmann::json::object()).at("sessionExecutionId")=="0");
            }
            ok("shutdown",nlohmann::json::object());CloseHandle(connection);connection=INVALID_HANDLE_VALUE;server.join();CHECK(serverResult==0);
            std::cout<<"AVR ordinary IPC: created=builtin checkedProfile=explicit invalidCreation="<<refused<<" epochs=2 rate="<<rate
                     <<" edges=3,10,15 voltage=4.807692 identity=fresh native=explicit arena=absent dll=unloaded\n";
        }catch(...){if(connection!=INVALID_HANDLE_VALUE)CloseHandle(connection);if(server.joinable())server.join();throw;}
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
