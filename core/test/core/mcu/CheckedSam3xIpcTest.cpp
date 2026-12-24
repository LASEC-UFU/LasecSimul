// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/CoreApplication.hpp"
#include "ipc/Protocol.hpp"
#include "mcu/McuComponent.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <thread>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
using namespace lasecsimul;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
// The feedback net also carries the input pin's existing 10 MOhm floating
// stamp, in parallel with the 1 kOhm load (not present on the isolated output).
constexpr double expectedHigh=(3.3/46)/(1.0/46+1.0/1000+1e-7);
int main(int argc,char** argv){try{
    if(argc==3 && std::string(argv[1])=="--pipe"){app::CoreApplication host({argv[2]});return host.run();}
    CHECK(argc==5);const std::string rate=argv[4],pipe="sam-create-ipc-"+std::to_string(GetCurrentProcessId());
    app::CoreApplication app({pipe});auto& session=app.sessionForTesting();int serverResult=-1;HANDLE connection=INVALID_HANDLE_VALUE;
    std::thread server([&]{serverResult=app.run();});
    unsigned sequence=0;
    std::function<nlohmann::json(const std::string&,nlohmann::json)> request;
    try{
        const auto name="\\\\.\\pipe\\"+pipe;
        for(unsigned attempt=0;attempt<100 && connection==INVALID_HANDLE_VALUE;++attempt){connection=CreateFileA(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);if(connection==INVALID_HANDLE_VALUE)Sleep(10);}
        CHECK(connection!=INVALID_HANDLE_VALUE);
        request=[&](const std::string& type,nlohmann::json payload){
            const auto id=std::to_string(++sequence),text=nlohmann::json{{"id",id},{"type",type},{"payload",payload},{"protocolVersion",ipc::PROTOCOL_VERSION}}.dump()+"\n";
            DWORD written=0;CHECK(WriteFile(connection,text.data(),DWORD(text.size()),&written,nullptr) && written==text.size());
            for(;;){std::string line;char c;DWORD count=0;while(ReadFile(connection,&c,1,&count,nullptr) && count){if(c=='\n')break;line+=c;}
                CHECK(!line.empty());auto response=nlohmann::json::parse(line);if(response.value("id",std::string{})==id)return response;}
        };
        auto ok=[&](const std::string& type,nlohmann::json payload){auto result=request(type,std::move(payload));if(!result.value("ok",false))throw std::runtime_error(type+": "+result.value("error",std::string{}));return result["payload"];};
        ok("hello",{{"clientVersion","0.1.0"}});
        const auto info=ok("inspectCheckedMcu",{{"profile","sam3x-pio-clock"},{"chipDescriptor",argv[2]}});
        CHECK(info.at("profile")=="sam3x-pio-clock" && info.at("model")=="cortex-m3" && info.at("pinIds").size()==103);
        CHECK(std::find(info.at("pinIds").begin(),info.at("pinIds").end(),"PB27")!=info.at("pinIds").end());
        CHECK(std::find(info.at("pinIds").begin(),info.at("pinIds").end(),"PC0")==info.at("pinIds").end());
        CHECK(!request("inspectCheckedMcu",{{"profile","avr-gpio"},{"chipDescriptor",argv[2]}}).value("ok",true));
        CHECK(!request("inspectCheckedMcu",{{"profile","unknown"},{"chipDescriptor",argv[2]}}).value("ok",true));
        CHECK(!request("inspectCheckedMcu",{{"profile","sam3x-pio-clock"},{"chipDescriptor",argv[2]},{"cpuLibrary",argv[1]}}).value("ok",true));
        CHECK(!GetModuleHandleA(argv[1]) && session.scheduler().nowNs()==0);
        nlohmann::json creation{{"typeId","mcu.checked"},{"checkedMcu",{{"profile","sam3x-pio-clock"},{"chipDescriptor",argv[2]}}},
            {"pins",nlohmann::json::array({{{"id","PB26"},{"x",0},{"y",0}},{{"id","PB27"},{"x",10},{"y",0}}})}};
        unsigned refused=0;
        for(const auto& patch:nlohmann::json::array({
            nlohmann::json{{"checkedMcu",{{"profile","unknown"},{"chipDescriptor",argv[2]}}}},
            nlohmann::json{{"checkedMcu",{{"profile","avr-gpio"},{"chipDescriptor",argv[2]}}}},
            nlohmann::json{{"checkedMcu",{{"profile","sam3x-pio-clock"},{"chipDescriptor","missing.lqchip"}}}},
            nlohmann::json{{"checkedMcu",{{"profile","sam3x-pio-clock"},{"chipDescriptor",argv[2]},{"cpuLibrary",argv[1]}}}},
            nlohmann::json{{"pins",nlohmann::json::array({{{"id","PC0"}}})}},
            nlohmann::json{{"pins",nlohmann::json::array({{{"id","PB27"}},{{"id","PB27"}}})}}
        })){auto invalid=creation;invalid.update(patch);CHECK(!request("addComponent",invalid).value("ok",true));++refused;}
        const auto chip=ok("addComponent",creation).at("instanceId").get<std::string>();CHECK(chip=="0");
        const auto resistor=ok("addComponent",{{"typeId","passive.resistor"},{"properties",{{"resistance",1000.0}}}}).at("instanceId").get<std::string>();
        const auto ground=ok("addComponent",{{"typeId","other.ground"}}).at("instanceId").get<std::string>();
        auto wire=[&](const std::string& a,const std::string& pa,const std::string& b,const std::string& pb){ok("connectWire",{{"from",{{"componentId",a},{"pinId",pa}}},{"to",{{"componentId",b},{"pinId",pb}}}});};
        wire(chip,"PB27",chip,"PB26");wire(chip,"PB27",resistor,"p1");wire(resistor,"p2",ground,"pin");
        CHECK(!GetModuleHandleA(argv[1]) && !session.mcuComponentForTesting(0)->firmwareRunning());
        nlohmann::json load{{"backend","lqemu-service"},{"instances",nlohmann::json::array({{{"instanceId",chip},{"cpuLibrary",argv[1]},
            {"chipDescriptor",argv[2]},{"firmwarePath",argv[3]},{"firmwareFormat","elf"}}})}};
        CHECK(!request("loadMcuFirmwareGroup",load).value("ok",true) && !GetModuleHandleA(argv[1]));
        ok("setSimulationConfig",{{"realTimeRate",rate=="switch"?1:std::stod(rate)}});ok("start",{{"startPaused",true}});
        const auto execution=ok("getExecutionIdentity",nlohmann::json::object()).at("sessionExecutionId");CHECK(execution!="0");
        uint64_t generation=0,instance=0;
        for(unsigned epoch=0;epoch<3;++epoch){
            if(rate=="switch")ok("setSimulationConfig",{{"realTimeRate",1}});
            const auto start=session.scheduler().nowNs();std::vector<unsigned> samples;std::exception_ptr failure;
            auto at=[&](uint64_t offset,bool high){session.scheduler().scheduleAt(start+offset,[&,high]{try{
                const double output=session.nodeVoltageOfPin(0,"PB27"),input=session.nodeVoltageOfPin(0,"PB26");
                if(high?std::abs(output-expectedHigh)>=1e-5:output>=0.001)
                    std::cerr<<"SAM IPC sample ns="<<session.scheduler().nowNs()<<" high="<<high<<" out="<<output<<" in="<<input<<'\n'<<session.mcuComponentForTesting(0)->qemuLogs();
                CHECK(std::abs(output-input)<1e-6);CHECK(high?std::abs(output-expectedHigh)<1e-5:output<0.001);
                samples.push_back(high?1:0);if(!high)session.scheduler().pause();
            }catch(...){failure=std::current_exception();session.scheduler().pause();}});};
            at(18000000,true);at(22000000,false);
            if(rate=="switch"){
                session.scheduler().scheduleAt(start+10000000,[&]{session.scheduler().setRealTimeRate(3);});
                session.scheduler().scheduleAt(start+19000000,[&]{session.scheduler().setRealTimeRate(0);});
            }
            const auto loaded=ok("loadMcuFirmwareGroup",load);CHECK(loaded.at("backend")=="lqemu-service" && loaded.at("instances").size()==1);
            const auto identity=loaded.at("instances")[0].at("runtimeIdentity");CHECK(identity.at("sessionExecutionId")==execution);
            const auto next=std::stoull(identity.at("launchGeneration").get<std::string>()),owner=std::stoull(identity.at("runtimeInstanceId").get<std::string>());
            CHECK(next>generation && owner && (!instance || owner==instance));generation=next;instance=owner;
            ok("resume",nlohmann::json::object());const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(60);
            while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<end);Sleep(1);}if(failure)std::rethrow_exception(failure);
            CHECK((samples==std::vector<unsigned>{1,0}) && session.scheduler().nowNs()==start+22000000);
            CHECK(session.mcuComponentForTesting(0)->firmwareRunning() && session.mcuComponentForTesting(0)->health()==PluginHealthStatus::Ok && !session.mcuComponentForTesting(0)->arenaBridge().isOpen());
            const auto publicationEnd=std::chrono::steady_clock::now()+std::chrono::seconds(1);
            for(;;){const auto voltages=ok("getNodeVoltages",{{"probes",nlohmann::json::array({{{"key","led"},{"instanceId",chip},{"pinId","PB27"}}})}});
                if(voltages.at("values").at("led").get<double>()<0.001)break;CHECK(std::chrono::steady_clock::now()<publicationEnd);Sleep(1);}
            ok("stopMcuFirmware",{{"instanceId",chip}});CHECK(!session.mcuComponentForTesting(0)->firmwareRunning());
            std::cout<<"SAM IPC EPOCH "<<epoch<<" high@18000000 low@22000000 feedback=electrical generation="<<generation<<'\n';
        }
        ok("stop",nlohmann::json::object());CHECK(ok("getExecutionIdentity",nlohmann::json::object()).at("sessionExecutionId")=="0");
        ok("shutdown",nlohmann::json::object());CloseHandle(connection);connection=INVALID_HANDLE_VALUE;server.join();CHECK(!serverResult);
        std::cout<<"SAM ordinary IPC profile=sam3x-pio-clock pins=103 refused="<<refused<<" epochs=3 SDK=upstream feedback=electrical rate="<<rate<<" arena=absent\n";
    }catch(...){if(connection!=INVALID_HANDLE_VALUE){if(request)try{request("shutdown",nlohmann::json::object());}catch(...){}CloseHandle(connection);}if(server.joinable())server.join();throw;}
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
