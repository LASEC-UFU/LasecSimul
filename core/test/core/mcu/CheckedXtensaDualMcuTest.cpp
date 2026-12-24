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
class CohortGpio final:public QemuModule {
    std::shared_ptr<DeviceState> state;std::function<bool()> complete;
public:
    CohortGpio(std::shared_ptr<DeviceState> s,std::function<bool()> done):QemuModule(ModuleKind::Gpio,0,0x40000000,0x4000000b),state(std::move(s)),complete(std::move(done)){}
    void reset() override {state->output=false;state->input=false;}
    uint64_t readRegister(uint64_t a) override {if(a!=memStart()+4)throw std::runtime_error("read address");++state->reads;state->readAt=state->scheduler->nowNs();return state->input;}
    void writeRegister(uint64_t a,uint64_t v) override {writeRegisterAt(a,v,state->scheduler->nowNs());}
    void writeRegisterAt(uint64_t a,uint64_t v,uint64_t at) override {++state->writes;if(a==memStart()){state->output=(v&1)!=0;state->writeAt=at;}else{if(a!=memStart()+8)throw std::runtime_error("write address");state->echo=static_cast<uint32_t>(v);state->echoAt=at;if(complete())state->scheduler->pause();}}
    bool isOutputEnabled(uint32_t bit) const override {return bit==0;}
    bool outputLevel(uint32_t bit) const override {return bit==0 && state->output;}
    void setInputLevel(uint32_t bit,bool value) override {if(bit==1)state->input=value;}
};
class CohortAdapter final:public IMcuAdapter {
    std::shared_ptr<DeviceState> state;std::function<bool()> complete;
    const std::array<MemoryRegion,1> regions{{{0x40000000,0x4000000b,ModuleKind::Gpio,0}}};
    const std::array<PinMapping,2> pins{{{"OUT",ModuleKind::Gpio,0,0},{"IN",ModuleKind::Gpio,0,1}}};
public:
    CohortAdapter(std::shared_ptr<DeviceState> s,std::function<bool()> done):state(std::move(s)),complete(std::move(done)){}
    const char* chipId() const override {return "xtensa-cohort-laboratory";}
    QemuLaunchSpec buildLaunchArgs(std::string_view) const override {throw std::runtime_error("legacy launch");}
    std::span<const MemoryRegion> memoryRegions() const override {return regions;}
    std::span<const PinMapping> pinMap() const override {return pins;}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {std::vector<std::unique_ptr<QemuModule>> out;out.push_back(std::make_unique<CohortGpio>(state,complete));return out;}
};
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==12);const double factor=std::stod(argv[4]);const uint64_t firstOrigin=std::stoull(argv[5]),hz=std::stoull(argv[6]);
    const unsigned epochs=std::stoul(argv[11]);CHECK(epochs>1 && epochs<=100);
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    std::array<std::shared_ptr<DeviceState>,2> states{std::make_shared<DeviceState>(),std::make_shared<DeviceState>()};for(auto& state:states)state->scheduler=&session.scheduler();
    auto complete=[&]{return states[0]->echo && states[1]->echo;};
    for(unsigned i=0;i<2;++i)session.components().registerFactory("checked"+std::to_string(i),[&,i](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::make_unique<CohortAdapter>(states[i],complete),session.scheduler());});
    session.components().registerFactory("v",[](const ComponentParams&){return std::make_unique<components::FixedVolt>(Pin{"p"},3.3,true);});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const std::array<uint32_t,2> chips{session.addComponent("checked0",{}),session.addComponent("checked1",{})};
    const auto voltage=session.addComponent("v",{}),ground=session.addComponent("g",{});
    for(const auto chip:chips){const auto resistor=session.addComponent("r",{});session.connectWire(chip,"IN",voltage,"p");session.connectWire(chip,"OUT",resistor,"p");session.connectWire(resistor,"n",ground,"p");}
    std::array<mcu::McuComponent*,2> components{session.mcuComponentForTesting(chips[0]),session.mcuComponentForTesting(chips[1])};CHECK(components[0] && components[1]);
    session.scheduler().setRealTimeRate(factor);if(firstOrigin)session.scheduler().runUntil(firstOrigin);session.scheduler().pause();session.scheduler().start();
    uint64_t nativeUnits=0;
    for(unsigned epoch=0;epoch<epochs;++epoch){
        auto image=mcu::loadCheckedFirmwareFile(file);CHECK(image.entryPoint);
        std::vector<std::weak_ptr<void>> leases;for(const auto& map:image.memory)leases.emplace_back(map.bytes?std::shared_ptr<void>(map.bytes):map.owner);
        const auto origin=session.scheduler().nowNs();
        // Independent reference arithmetic, including fractional epoch phase,
        // whole-ns CCOUNT, 32.32-ns input clock and one native yield before compare.
        const uint64_t baseNs=nativeUnits*1000000000/hz,zeroNs=(nativeUnits+10)*1000000000/hz,compareNs=(nativeUnits+13)*1000000000/hz;
        const uint64_t period=(UINT64_C(1000000000)<<32)/hz;
        const uint64_t atCompare=(((compareNs-baseNs)<<32)/period)-(((zeroNs-baseNs)<<32)/period);
        const uint64_t deadline=compareNs+((1000-atCompare)*period>>32);
        const uint64_t wake=(deadline*hz-nativeUnits*1000000000+999999999)/1000000000;
        const uint64_t output=8,read=wake+1,echo=wake+2;
        if(!epoch)CHECK(output==std::stoull(argv[7]) && read==std::stoull(argv[8]) && echo==std::stoull(argv[9]) && deadline==std::stoull(argv[10]));
        auto edge=[&](uint64_t units){
            const uint64_t product=(nativeUnits+units)*UINT64_C(1000000000000);
            const uint64_t ps=product/hz-nativeUnits*UINT64_C(1000000000000)/hz+(product%hz!=0);
            return origin+(ps+999)/1000;
        };
        // Core 0 performs the idle transaction, retaining its first own cycle
        // boundary after the native whole-ns deadline. The awakened peer is
        // rejoined by lq_icount_update_global/join_completed at that deadline
        // with phase zero, before its first handler instruction. Distinct
        // fractional lattices can yield different integer-ns handler edges.
        auto peerEdge=[&](uint64_t instructions){
            const uint64_t anchorPs=nativeUnits*UINT64_C(1000000000000)/hz;
            const uint64_t elapsedPs=deadline*1000-anchorPs+(instructions*UINT64_C(1000000000000)+hz-1)/hz;
            return origin+(elapsedPs+999)/1000;
        };
        session.scheduler().submitOwnerTask([&]{for(auto& state:states){*state=DeviceState{};state->scheduler=&session.scheduler();}}).get();
        auto peer=mcu::loadCheckedFirmwareFile(file);peer.memory=image.memory;
        std::vector<mcu::CheckedMcuLaunch> launches;launches.push_back({chips[0],std::move(image)});launches.push_back({chips[1],std::move(peer)});
        const auto identities=session.loadCheckedMcuFirmwareGroup(std::move(launches));CHECK(identities.size()==2 && identities[0].sessionExecutionId && identities[1].sessionExecutionId==identities[0].sessionExecutionId);
        for(auto* component:components)CHECK(component->firmwareRunning() && !component->arenaBridge().isOpen());for(const auto& lease:leases)CHECK(!lease.expired());
        session.scheduler().resume();const auto timeout=std::chrono::steady_clock::now()+std::chrono::seconds(20);
        while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<timeout);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        session.scheduler().submitOwnerTask([&]{for(unsigned i=0;i<2;++i){const auto& state=states[i];auto* component=components[i];const auto chip=chips[i];
            const uint64_t expectedRead=i?peerEdge(1):edge(read),expectedEcho=i?peerEdge(2):edge(echo);
            CHECK(state->writes==2 && state->reads==1 && state->echo==1 && state->output);
            if(state->writeAt!=edge(output) || state->readAt!=expectedRead || state->echoAt!=expectedEcho)
                throw std::runtime_error("epoch="+std::to_string(epoch)+" core="+std::to_string(i)+" edges actual="+std::to_string(state->writeAt)+","+std::to_string(state->readAt)+","+std::to_string(state->echoAt)+" expected="+std::to_string(edge(output))+","+std::to_string(expectedRead)+","+std::to_string(expectedEcho));
            CHECK(component->clockNs()==expectedEcho-origin && component->firmwareRunning());
            CHECK(session.nodeVoltageOfPin(chip,"OUT")>3.0 && session.nodeVoltageOfPin(chip,"IN")>3.0);
        }}).get();
        session.stopMcuFirmware(chips[0]);CHECK(!components[0]->firmwareRunning() && components[1]->firmwareRunning());for(const auto& lease:leases)CHECK(!lease.expired());
        session.stopMcuFirmware(chips[1]);CHECK(!components[1]->firmwareRunning());for(const auto& lease:leases)CHECK(lease.expired());
        std::cout<<"XTENSA DUAL CIRCUIT epoch="<<epoch<<" origin="<<origin<<" factor="<<factor<<" write="<<edge(output)<<" read="<<edge(read)<<" echo="<<edge(echo)<<" peerRead="<<peerEdge(1)<<" peerEcho="<<peerEdge(2)<<" nativeDeadline="<<deadline<<" units="<<nativeUnits+echo<<'\n';
        nativeUnits+=echo;
    }
    session.stopSimulation();for(const auto chip:chips)session.removeComponent(chip);session.shutdown();
    std::cout<<"XTENSA DUAL CORE epochs="<<epochs<<" cores=2 shared=retired pins=3.3V CCOMPARE=wake arena=absent leases=retired\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
