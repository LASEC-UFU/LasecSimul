// SPDX-License-Identifier: GPL-3.0-or-later
// Original Arduino corpus: all analog pins/resolutions, native IRQ37 and sequences.
#include "mcu/lqemu/CheckedSam3xAdapter.hpp"
#include "mcu/McuComponent.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/sources/FixedVolt.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int main(int argc,char** argv){try{
    const bool wrong=argc==10 && std::string(argv[9])=="wrong-voltage";
    CHECK(argc==9 || wrong);const double factor=std::stod(argv[4]);const uint64_t origin=std::stoull(argv[5]);
    const bool service=std::string(argv[6])=="service";CHECK(service || std::string(argv[6])=="exclusive");
    const uint32_t stateAddress=std::stoul(argv[7],nullptr,0),initializedAddress=std::stoul(argv[8],nullptr,0);
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto first=mcu::loadCheckedFirmwareFile(file);
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    uint32_t chip=0,source=0;components::FixedVolt* digital=nullptr;uint8_t* stateBytes=nullptr;uint8_t* initialized=nullptr;
    bool high=false,low=false;std::exception_ptr failure;std::vector<CheckedSam3xAccess> trace;
    uint32_t lastPmc=UINT32_MAX,lastAdc=UINT32_MAX;uint64_t adcPolls=0;
    auto state=[&]{std::array<uint32_t,96> result{};CHECK(stateBytes);std::memcpy(result.data(),stateBytes,384);return result;};
    auto schedule=[&](uint64_t when,std::function<void()> action){session.scheduler().scheduleAt(when,[&,action]{try{action();}catch(...){failure=std::current_exception();session.scheduler().pause();}});};
    auto adapter=makeCheckedSam3xAdapter(first.descriptor,[&](const auto& event){
        if(!event.write && event.address==0x400e0668){if(event.value==lastPmc)return;lastPmc=event.value;}
        if(!event.write && event.address==0x400c0030){++adcPolls;if(event.value==lastAdc)return;lastAdc=event.value;}
        trace.push_back(event);
        if(event.write && event.address==0x400e1030 && (event.value&(1u<<27))){
            high=true;schedule(event.atNs+1,[&]{CHECK(std::abs(session.nodeVoltageOfPin(chip,"PB27")-3.3*1000/1046)<1e-5);});
            schedule(event.atNs+100000,[&]{digital->setVoltage(3.3);session.scheduler().markDirty(source);});
        }
        if(event.write && event.address==0x400e0e30 && (event.value&(1u<<14))){
            schedule(event.atNs+1000,[&]{session.scheduler().pause();});
        }
        if(high && event.write && event.address==0x400e1034 && (event.value&(1u<<27))){
            low=true;schedule(event.atNs+10000,[&]{CHECK(session.nodeVoltageOfPin(chip,"PB27")<0.001);session.scheduler().pause();});
        }
    });
    session.components().registerFactory("sam",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("d",[&](const ComponentParams&){auto v=std::make_unique<components::FixedVolt>(Pin{"p"},0,true);digital=v.get();return v;});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    chip=session.addComponent("sam",{});source=session.addComponent("d",{});const auto r=session.addComponent("r",{}),g=session.addComponent("g",{});
    session.connectWire(chip,"PB26",source,"p");session.connectWire(chip,"PB27",r,"p");session.connectWire(r,"n",g,"p");
    if(wrong){
        session.components().registerFactory("error-load",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000000);});
        const auto errorLoad=session.addComponent("error-load",{});session.connectWire(chip,"PA14",errorLoad,"p");session.connectWire(errorLoad,"n",g,"p");
    }
    const std::array<const char*,15> analogPins{"PA2","PA3","PA4","PA6","PA22","PA23","PA24","PA16","PB12","PB13","PB17","PB18","PB19","PB20","PB21"};
    for(unsigned ch=0;ch<15;++ch){
        const std::string type="analog-"+std::to_string(ch);
        session.components().registerFactory(type,[ch,wrong](const ComponentParams&){return std::make_unique<components::FixedVolt>(Pin{"p"},(wrong && ch==7)?0.825:(ch%5)*0.825,true);});
        const auto source=session.addComponent(type,{});session.connectWire(chip,analogPins[ch],source,"p");
    }
    session.scheduler().setRealTimeRate(factor);if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
    const unsigned epochs=service?3:1;uint64_t generation=0;
    for(unsigned epoch=0;epoch<epochs;++epoch){
        session.scheduler().submitOwnerTask([&]{high=low=false;failure=nullptr;lastPmc=lastAdc=UINT32_MAX;adcPolls=0;trace.clear();digital->setVoltage(0);session.scheduler().markDirty(source);}).get();
        const auto start=session.scheduler().nowNs();auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);
        std::vector<std::weak_ptr<void>> leases;std::vector<std::shared_ptr<void>> inspectionLeases;
        for(const auto& map:image.memory){
            leases.push_back(map.owner);if(map.access&2)std::memset(map.host,0xa5,map.size);
            if(stateAddress>=map.base && uint64_t(stateAddress)+384<=uint64_t(map.base)+map.size){stateBytes=static_cast<uint8_t*>(map.host)+(stateAddress-map.base);inspectionLeases.push_back(map.owner);}
            if(initializedAddress>=map.base && uint64_t(initializedAddress)+4<=uint64_t(map.base)+map.size){initialized=static_cast<uint8_t*>(map.host)+(initializedAddress-map.base);inspectionLeases.push_back(map.owner);}
        }
        CHECK(stateBytes && initialized && state()[0]==0xa5a5a5a5);
        if(service){std::vector<mcu::CheckedMcuLaunch> group;group.push_back({chip,std::move(image)});const auto ids=session.loadCheckedMcuFirmwareGroup(std::move(group));CHECK(ids.size()==1 && ids[0].launchGeneration>generation);generation=ids[0].launchGeneration;}
        else {const auto identity=session.loadCheckedMcuFirmware(chip,std::move(image));CHECK(identity.launchGeneration>generation);generation=identity.launchGeneration;}
        session.scheduler().resume();const auto timeout=std::chrono::steady_clock::now()+std::chrono::seconds(40);bool faulted=false;
        while(!session.scheduler().isPaused()){
            session.scheduler().submitOwnerTask([&]{faulted=session.mcuComponentForTesting(chip)->health()==PluginHealthStatus::Faulted;if(faulted)session.scheduler().pause();}).get();
            if(std::chrono::steady_clock::now()>=timeout){
                session.scheduler().submitOwnerTask([&]{
                    session.scheduler().pause();std::cerr<<session.mcuComponentForTesting(chip)->qemuLogs();
                    std::cerr<<"TIMEOUT now="<<session.scheduler().nowNs()-start<<" high="<<high<<" low="<<low<<" state=";
                    for(const auto v:state())std::cerr<<v<<' ';std::cerr<<'\n';
                    const auto begin=trace.size()>50?trace.size()-50:0;
                    for(size_t i=begin;i<trace.size();++i){const auto& e=trace[i];std::cerr<<"PENDING "<<e.atNs-start<<' '<<std::hex<<e.address<<' '<<e.value<<std::dec<<' '<<e.write<<'\n';}
                }).get();throw std::runtime_error("Arduino boot timeout");
            }
            if(!session.scheduler().isPaused())std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if(failure)std::rethrow_exception(failure);
        session.scheduler().submitOwnerTask([&]{
            const auto result=state();uint32_t marker=0;std::memcpy(&marker,initialized,4);
            std::cerr<<session.mcuComponentForTesting(chip)->qemuLogs();
            for(const auto& e:trace)std::cout<<"ARDUINO TRACE "<<epoch<<' '<<e.atNs-start<<' '<<e.hz<<' '<<e.address<<' '<<e.value<<' '<<e.write<<'\n';
            std::cout<<"ARDUINO STATE "<<epoch;for(const auto value:result)std::cout<<' '<<value;std::cout<<" adcPolls="<<adcPolls<<'\n';
            if(wrong){
                CHECK(!faulted && high && !low && marker==0x13579bdf && result[15]==20 && result[32]==256);
                CHECK(session.nodeVoltageOfPin(chip,"PA14")>3.29);
                std::cout<<"CORPUS NEGATIVE "<<epoch<<" wrong-voltage=detected guest-error=20 success=absent\n";return;
            }
            CHECK(!faulted && high && low && marker==0x13579bdf && result[0]==0x43544f52 && result[1]==0x41524455);
            CHECK(result[2]>=1 && result[3]>=1000 && result[4]==0 && result[5]==2 && result[6]==1 && result[7]==28);
            CHECK(result[8]==1 && result[9]==512 && result[10]>=3 && result[11]>=result[3]+2000 && result[15]==0 && adcPolls>0);
            CHECK(result[12]==1 && result[13]==53 && result[14]==2048 && !result[26] && session.mcuComponentForTesting(chip)->health()==PluginHealthStatus::Ok);
            CHECK((result[16]&0x03007fff)==0x03007fff && result[17]==0 && result[18]==0xefff && !(result[19]&0x03007fff));
            CHECK((result[20]&0x03007fff)==0x03004081 && result[21]==0 && result[22]==2048 && result[23]==4095 && !(result[24]&0x03007fff));
            CHECK((result[25]&0x80000000)!=0);
            const std::array<unsigned,12> channels{7,6,5,4,3,2,1,0,10,11,12,13};
            auto expected=[](unsigned ch){return ch%5==4?4095u:(ch%5)*1024;};
            for(unsigned pin=0;pin<12;++pin){CHECK(result[32+pin]==(expected(channels[pin])>>2));CHECK(result[44+pin]==expected(channels[pin]));}
            for(unsigned ch=0;ch<15;++ch)CHECK(result[64+ch]==expected(ch));
            CHECK(session.nodeVoltageOfPin(chip,"PA14")<0.001);
        }).get();
        session.stopMcuFirmware(chip);inspectionLeases.clear();for(const auto& lease:leases)CHECK(lease.expired());stateBytes=initialized=nullptr;
    }
    session.stopSimulation();session.shutdown();
    if(wrong)std::cout<<"ARDUINO ADC NEGATIVE epochs="<<epochs<<" wrong-voltage=detected maps=retired\n";
    else std::cout<<"ARDUINO ADC CORPUS epochs="<<epochs<<" USB=enabled SDK=original analog=12x10,12 IRQ37=53 numeric=15 permuted=3 setup=real loop=real RAM=poisoned maps=retired\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
