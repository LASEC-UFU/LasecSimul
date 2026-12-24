// SPDX-License-Identifier: GPL-3.0-or-later
// Original SDK Serial runs through native IRQ8 and the Core electrical solve.
#include "mcu/lqemu/CheckedSam3xAdapter.hpp"
#include "mcu/McuComponent.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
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
    CHECK(argc==9 || argc==10);const bool unwired=argc==10 && std::string(argv[9])=="unwired";CHECK(argc==9 || unwired);
    const double factor=std::stod(argv[4]);const uint64_t origin=std::stoull(argv[5]);const bool service=std::string(argv[6])=="service";
    CHECK(service || std::string(argv[6])=="exclusive");
    const uint32_t address=std::stoul(argv[7],nullptr,0),initAddress=std::stoul(argv[8],nullptr,0);
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto first=mcu::loadCheckedFirmwareFile(file);
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    uint32_t chip=0;uint8_t* bytes=nullptr;uint8_t* initialized=nullptr;bool high=false,low=false,error=false;
    unsigned phase=0,samples=0,rhrReads=0,thrWrites=0;uint32_t lastSr=UINT32_MAX;
    std::array<bool,5> started{};std::exception_ptr failure;std::vector<CheckedSam3xAccess> trace;
    const std::array<unsigned,16> payload{0,0x55,0xa6,0xff,0x80,1,0x7f,0xaa,0x10,8,4,2,0xfe,0x81,0x33,0xcc};
    auto state=[&]{std::array<uint32_t,32> v{};CHECK(bytes);std::memcpy(v.data(),bytes,128);return v;};
    auto schedule=[&](uint64_t at,std::function<void()> action){session.scheduler().scheduleAt(at,[&,action]{try{action();}catch(...){failure=std::current_exception();session.scheduler().pause();}});};
    auto adapter=makeCheckedSam3xAdapter(first.descriptor,[&](const CheckedSam3xAccess& e){
        if(e.address>=0x400e0800 && e.address<0x400e0928){
            if(!e.write && e.address==0x400e0814){if(e.value==lastSr)return;lastSr=e.value;}
            trace.push_back(e);
            if(e.write && e.address==0x400e0804){CHECK(phase<5 && e.value==(phase<<9));++phase;}
            if(!e.write && e.address==0x400e0818)++rhrReads;
            if(e.write && e.address==0x400e081c){
                ++thrWrites;CHECK(phase>0);const unsigned p=phase-1;
                if(!started[p]){
                    started[p]=true;const unsigned bits=p==4?10:11;
                    for(unsigned frame=0;frame<16;++frame)for(unsigned slot=0;slot<bits;++slot){
                        const unsigned value=payload[frame];bool expected;
                        if(!slot)expected=false;else if(slot==bits-1)expected=true;
                        else if(slot<=8)expected=((value>>(slot-1))&1)!=0;
                        else {unsigned ones=0;for(unsigned b=0;b<8;++b)ones+=(value>>b)&1;expected=p==3 || (p<2 && ((ones+p)&1));}
                        const uint64_t halfBit=uint64_t(2*(frame*bits+slot)+1)*720;
                        const uint64_t at=e.atNs+(halfBit*1000000000+168000000-1)/168000000;
                        schedule(at,[&,expected,p,frame,slot,at]{
                            const double voltage=session.nodeVoltageOfPin(chip,"PA9");
                            // 46-ohm driver, external 1M load, and the routed
                            // receiver's 100k pull-up. Low is ~1.52 mV, not 0.
                            const double rxConductance=unwired?0:1.0/100000;
                            const double expectedVolts=((expected?3.3:0)/46+3.3*rxConductance)/(1.0/46+rxConductance+1.0/1000000);
                            if(std::abs(voltage-expectedVolts)>1e-6)std::cerr<<"WIRE MISMATCH phase="<<p<<" frame="<<frame<<" slot="<<slot<<" at="<<at<<" expected="<<expectedVolts<<" volts="<<voltage<<'\n';
                            CHECK(std::abs(voltage-expectedVolts)<1e-6);
                            if(!unwired)CHECK(std::abs(voltage-session.nodeVoltageOfPin(chip,"PA8"))<1e-8);
                            ++samples;
                        });
                    }
                }
            }
        }
        if(e.write && e.address==0x400e1030 && (e.value&(1u<<27)))high=true;
        if(high && e.write && e.address==0x400e1034 && (e.value&(1u<<27))){low=true;schedule(e.atNs+1000,[&]{session.scheduler().pause();});}
        if(e.write && e.address==0x400e0e30 && (e.value&(1u<<14))){error=true;schedule(e.atNs+1000,[&]{session.scheduler().pause();});}
    });
    session.components().registerFactory("sam",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    chip=session.addComponent("sam",{});const auto r=session.addComponent("r",{}),g=session.addComponent("g",{});
    session.connectWire(chip,"PA9",r,"p");session.connectWire(r,"n",g,"p");
    if(!unwired)session.connectWire(chip,"PA9",chip,"PA8");
    session.scheduler().setRealTimeRate(factor);if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
    const unsigned epochs=service?3:1;uint64_t generation=0;
    for(unsigned epoch=0;epoch<epochs;++epoch){
        session.scheduler().submitOwnerTask([&]{high=low=error=false;phase=samples=rhrReads=thrWrites=0;lastSr=UINT32_MAX;started={};failure=nullptr;trace.clear();}).get();
        const auto start=session.scheduler().nowNs();auto image=epoch?mcu::loadCheckedFirmwareFile(file):std::move(first);
        std::vector<std::weak_ptr<void>> leases;std::vector<std::shared_ptr<void>> inspection;
        for(const auto& map:image.memory){
            leases.push_back(map.owner);if(map.access&2)std::memset(map.host,0xa5,map.size);
            if(address>=map.base && uint64_t(address)+128<=uint64_t(map.base)+map.size){bytes=static_cast<uint8_t*>(map.host)+(address-map.base);inspection.push_back(map.owner);}
            if(initAddress>=map.base && uint64_t(initAddress)+4<=uint64_t(map.base)+map.size){initialized=static_cast<uint8_t*>(map.host)+(initAddress-map.base);inspection.push_back(map.owner);}
        }
        CHECK(bytes && initialized && state()[0]==0xa5a5a5a5);
        if(service){std::vector<mcu::CheckedMcuLaunch> group;group.push_back({chip,std::move(image)});const auto ids=session.loadCheckedMcuFirmwareGroup(std::move(group));CHECK(ids.size()==1 && ids[0].launchGeneration>generation);generation=ids[0].launchGeneration;}
        else {const auto id=session.loadCheckedMcuFirmware(chip,std::move(image));CHECK(id.launchGeneration>generation);generation=id.launchGeneration;}
        session.scheduler().resume();const auto timeout=std::chrono::steady_clock::now()+std::chrono::seconds(40);bool faulted=false;
        while(!session.scheduler().isPaused()){
            session.scheduler().submitOwnerTask([&]{faulted=session.mcuComponentForTesting(chip)->health()==PluginHealthStatus::Faulted;if(faulted)session.scheduler().pause();}).get();
            if(std::chrono::steady_clock::now()>=timeout){session.scheduler().submitOwnerTask([&]{session.scheduler().pause();std::cerr<<session.mcuComponentForTesting(chip)->qemuLogs();for(auto v:state())std::cerr<<v<<' ';std::cerr<<'\n';}).get();throw std::runtime_error("UART timeout");}
            if(!session.scheduler().isPaused())std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if(failure){session.scheduler().submitOwnerTask([&]{
            std::cerr<<session.mcuComponentForTesting(chip)->qemuLogs();
            for(const auto& e:trace)std::cerr<<"PENDING "<<e.atNs-start<<' '<<e.address<<' '<<e.value<<' '<<e.write<<'\n';
            for(const auto v:state())std::cerr<<v<<' ';std::cerr<<'\n';
        }).get();std::rethrow_exception(failure);}
        session.scheduler().submitOwnerTask([&]{
            for(const auto& e:trace)std::cout<<"UART TRACE "<<epoch<<' '<<e.atNs-start<<' '<<e.hz<<' '<<e.address<<' '<<e.value<<' '<<e.write<<'\n';
            const auto result=state();uint32_t marker=0;std::memcpy(&marker,initialized,4);
            std::cout<<"UART STATE "<<epoch;for(const auto v:result)std::cout<<' '<<v;std::cout<<" samples="<<samples<<" RHR="<<rhrReads<<" THR="<<thrWrites<<'\n';
            std::cerr<<session.mcuComponentForTesting(chip)->qemuLogs();CHECK(!faulted && high && marker==0x13579bdf && result[0]==0x43544f52 && result[1]==0x41524455);
            if(unwired){CHECK(error && !low && result[15]==20 && result[6]==1 && result[7]==0 && rhrReads==0 && thrWrites==16 && samples==176);}
            else {CHECK(low && !error && result[15]==0 && result[4]==2 && result[5]==5 && result[6]==5 && result[7]==80 && phase==5 && samples==864 && rhrReads==80 && thrWrites==80);for(unsigned p=0;p<5;++p)CHECK(result[8+p]==45);}
            const auto properties=session.mcuComponentForTesting(chip)->propertyDescriptors();
            auto get=[&](const char* name){for(const auto& property:properties)if(property.name==name)return property.get();throw std::runtime_error("missing monitor property");};
            std::string expected;const char* hex="0123456789abcdef";
            for(unsigned p=0;p<(unwired?1u:5u);++p)for(const auto value:payload){expected+=hex[value>>4];expected+=hex[value&15];}
            CHECK(std::get<std::string>(get("uart0_tx_monitor_hex"))==expected);
            CHECK(std::get<std::string>(get("uart0_rx_monitor_hex"))==(unwired?std::string{}:expected));
            CHECK(std::get<std::string>(get("uart0_tx_monitor_hex")).empty() && std::get<std::string>(get("uart0_rx_monitor_hex")).empty());
            CHECK(std::get<double>(get("uart0_tx_monitor_dropped_count"))==0 && std::get<double>(get("uart0_rx_monitor_dropped_count"))==0);
            std::cout<<"UART MONITOR "<<epoch<<" tx="<<(unwired?16:80)<<" rx="<<(unwired?0:80)<<" duplicates=0 dropped=0\n";
        }).get();
        session.stopMcuFirmware(chip);inspection.clear();for(const auto& lease:leases)CHECK(lease.expired());bytes=initialized=nullptr;
    }
    session.stopSimulation();session.shutdown();
    std::cout<<"ARDUINO UART epochs="<<epochs<<" SDK=original USB=enabled parity="<<(unwired?1:5)<<" bytes="<<(unwired?0:80)<<" wireSamples="<<(unwired?176:864)<<" IRQ8=SDK-handler maps=retired negative="<<(unwired?"unwired-detected":"none")<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
