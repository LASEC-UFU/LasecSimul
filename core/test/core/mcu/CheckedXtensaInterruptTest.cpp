// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedMcuTestBoard.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include "mcu/lqemu/CheckedEsp32InterruptAdapter.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "mcu/lqemu/CheckedEpochSource.hpp"
#include "mcu/lqemu/CheckedFirmwareProfile.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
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
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
class CompletionGpio final:public QemuModule {
    std::shared_ptr<DeviceState> s;std::function<bool()> done;
public:
    CompletionGpio(std::shared_ptr<DeviceState> state,std::function<bool()> complete):QemuModule(ModuleKind::Gpio,0,0x40000000,0x4000000b),s(std::move(state)),done(std::move(complete)){}
    void reset() override {s->output=false;s->input=false;}
    uint64_t readRegister(uint64_t address) override {if(address!=memStart()+4)throw std::runtime_error("GPIO address");++s->reads;s->readAt=s->scheduler->nowNs();return s->input;}
    void writeRegister(uint64_t address,uint64_t value) override {writeRegisterAt(address,value,s->scheduler->nowNs());}
    void writeRegisterAt(uint64_t address,uint64_t value,uint64_t at) override {++s->writes;if(address==memStart()){s->output=(value&1)!=0;s->writeAt=at;}else{if(address!=memStart()+8)throw std::runtime_error("GPIO address");s->echo=static_cast<uint32_t>(value);s->echoAt=at;if(done())s->scheduler->pause();}}
    bool isOutputEnabled(uint32_t bit) const override {return bit==0;}
    bool outputLevel(uint32_t bit) const override {return bit==0 && s->output;}
    void setInputLevel(uint32_t bit,bool level) override {if(bit==1)s->input=level;}
};
// Test-only composition: real interrupt adapter plus observable lab GPIO.
class TestAdapter final:public IMcuAdapter,public CheckedEpochSource,public CheckedAcceptedInputs,public CheckedIrqSource,public CheckedFirmwareProfile {
    std::unique_ptr<IMcuAdapter> irq;std::shared_ptr<DeviceState> state;std::function<bool()> done;
    std::vector<MemoryRegion> regions;
    const std::array<PinMapping,2> pins{{{"OUT",ModuleKind::Gpio,0,0},{"IN",ModuleKind::Gpio,0,1}}};
public:
    TestAdapter(std::unique_ptr<IMcuAdapter> adapter,std::shared_ptr<DeviceState> s,std::function<bool()> complete):irq(std::move(adapter)),state(std::move(s)),done(std::move(complete)){
        regions.assign(irq->memoryRegions().begin(),irq->memoryRegions().end());regions.push_back({0x40000000,0x4000000b,ModuleKind::Gpio,0});
    }
    const char* chipId() const override {return irq->chipId();}
    QemuLaunchSpec buildLaunchArgs(std::string_view) const override {throw std::runtime_error("legacy launch");}
    std::span<const MemoryRegion> memoryRegions() const override {return regions;}
    std::span<const PinMapping> pinMap() const override {return pins;}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {auto out=irq->createModules();out.push_back(std::make_unique<CompletionGpio>(state,done));return out;}
    void startCheckedEpoch(uint64_t at) override {dynamic_cast<CheckedEpochSource&>(*irq).startCheckedEpoch(at);}
    void stopCheckedEpoch() override {dynamic_cast<CheckedEpochSource&>(*irq).stopCheckedEpoch();}
    bool usesAcceptedInputs() const override {return true;}
    bool acceptInputs(uint64_t at) override {return dynamic_cast<CheckedAcceptedInputs&>(*irq).acceptInputs(at);}
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t at) override {return dynamic_cast<CheckedIrqSource&>(*irq).sampleCheckedIrqs(at);}
    bool acceptsCheckedDescriptor(std::span<const uint8_t> bytes) const override {return dynamic_cast<CheckedFirmwareProfile&>(*irq).acceptsCheckedDescriptor(bytes);}
};
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==9);const double factor=std::stod(argv[4]);const uint64_t origin=std::stoull(argv[5]);const uint32_t software=std::stoul(argv[6]),status0=std::stoul(argv[7]),status1=std::stoul(argv[8]);
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto profile=mcu::loadCheckedFirmwareFile(file);
    auto group=std::make_shared<CheckedEsp32InterruptGroup>(profile.descriptor);profile.memory.clear();
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    std::array<std::shared_ptr<DeviceState>,2> states{std::make_shared<DeviceState>(),std::make_shared<DeviceState>()};for(auto& state:states)state->scheduler=&session.scheduler();
    auto complete=[&]{return states[0]->echo && states[1]->echo;};std::vector<CheckedEsp32InterruptGroup::Access> trace;
    group->observe([&](const auto& event){trace.push_back(event);});
    for(unsigned i=0;i<2;++i)session.components().registerFactory("cpu"+std::to_string(i),[&,i](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::make_unique<TestAdapter>(makeCheckedEsp32InterruptAdapter(group,i),states[i],complete),session.scheduler());});
    session.components().registerFactory("v",[](const ComponentParams&){return std::make_unique<components::FixedVolt>(Pin{"p"},3.3,true);});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const std::array<uint32_t,2> chips{session.addComponent("cpu0",{}),session.addComponent("cpu1",{})};const auto voltage=session.addComponent("v",{}),ground=session.addComponent("g",{});
    for(const auto chip:chips){const auto resistor=session.addComponent("r",{});session.connectWire(chip,"IN",voltage,"p");session.connectWire(chip,"OUT",resistor,"p");session.connectWire(resistor,"n",ground,"p");}
    session.scheduler().setRealTimeRate(factor);if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
    for(unsigned epoch=0;epoch<3;++epoch){
        const auto start=session.scheduler().nowNs();auto first=mcu::loadCheckedFirmwareFile(file),second=mcu::loadCheckedFirmwareFile(file);second.memory=first.memory;
        std::vector<std::weak_ptr<void>> leases;for(const auto& map:first.memory)leases.emplace_back(map.bytes?std::shared_ptr<void>(map.bytes):map.owner);
        session.scheduler().submitOwnerTask([&]{trace.clear();for(auto& state:states){*state=DeviceState{};state->scheduler=&session.scheduler();}}).get();
        std::vector<mcu::CheckedMcuLaunch> launches;launches.push_back({chips[0],std::move(first)});launches.push_back({chips[1],std::move(second)});
        CHECK(session.loadCheckedMcuFirmwareGroup(std::move(launches)).size()==2);session.scheduler().resume();const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(15);
        while(!session.scheduler().isPaused()){
            if(std::chrono::steady_clock::now()>=until){
                session.scheduler().submitOwnerTask([&]{
                    std::cerr<<"IRQ timeout epoch="<<epoch<<" now="<<session.scheduler().nowNs()<<" start="<<start<<'\n';
                    for(const auto& e:trace)std::cerr<<"PENDING TRACE "<<e.atNs-start<<' '<<e.cpu<<' '<<e.write<<' '<<e.address<<' '<<e.value<<' '<<e.outputs[0]<<' '<<e.outputs[1]<<'\n';
                }).get();
                throw std::runtime_error("intercore IRQ did not complete");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        session.scheduler().submitOwnerTask([&]{
            uint64_t sendApp=0,sendPro=0,ackApp=0,ackPro=0;bool readback=false,raw0=false,raw1=false;unsigned resetReads=0;
            for(const auto& event:trace){
                CHECK(event.atNs>=start);
                if(event.write && event.address==software){if(event.value==1)sendApp=event.atNs;else if(event.cpu==1)ackApp=event.atNs;}
                if(event.write && event.address==software+4){if(event.value==1)sendPro=event.atNs;else if(event.cpu==0)ackPro=event.atNs;}
                if(!event.write && event.address==software)readback=event.value==1;
                if(!event.write && event.address==status0)raw0=event.value!=0;
                if(!event.write && event.address==status1)raw1=event.value!=0;
                if(!event.write && event.value==16 && event.address!=status0 && event.address!=status1 && event.address!=software)++resetReads;
                std::cout<<"TRACE "<<epoch<<' '<<event.atNs-start<<' '<<event.cpu<<' '<<event.write<<' '<<event.address<<' '<<event.value<<' '<<event.outputs[0]<<' '<<event.outputs[1]<<'\n';
            }
            CHECK(sendApp && sendPro && ackApp>=sendApp && sendPro>=ackApp && ackPro>=sendPro && readback && raw0 && raw1 && resetReads==2);
            const auto snapshot=group->snapshot();CHECK(snapshot.boundMask==3 && !snapshot.software && !snapshot.outputs[0] && !snapshot.outputs[1]);
            for(unsigned i=0;i<2;++i){CHECK(states[i]->reads==1 && states[i]->writes==2 && states[i]->output && states[i]->echo==1);CHECK(states[i]->readAt>(i?sendApp:sendPro));CHECK(session.nodeVoltageOfPin(chips[i],"OUT")>3.0 && session.nodeVoltageOfPin(chips[i],"IN")>3.0);
                std::cout<<"GPIO "<<epoch<<' '<<i<<' '<<states[i]->readAt-start<<' '<<states[i]->writeAt-start<<' '<<states[i]->echoAt-start<<'\n';}
        }).get();
        session.stopMcuFirmware(chips[0]);for(const auto& lease:leases)CHECK(!lease.expired());session.stopMcuFirmware(chips[1]);for(const auto& lease:leases)CHECK(lease.expired());
        session.scheduler().submitOwnerTask([&]{const auto snapshot=group->snapshot();CHECK(!snapshot.boundMask && !snapshot.software && !snapshot.outputs[0] && !snapshot.outputs[1]);}).get();
    }
    session.stopSimulation();for(const auto chip:chips)session.removeComponent(chip);session.shutdown();
    std::cout<<"ESP IRQ CORE model="<<profile.model<<" epochs=3 nativeIRQ=both ACK=cleared readback=1 pins=3.3V leases=retired\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
