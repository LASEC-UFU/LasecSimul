// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedMcuTestBoard.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/sources/FixedVolt.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include <cerrno>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
static void put32(std::vector<uint8_t>& b,size_t p,uint32_t n){for(unsigned i=0;i<4;++i)b.at(p+i)=static_cast<uint8_t>(n>>(8*i));}
int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==6 || argc==7 || argc==8);const bool badWidth=argc==7;
        const bool fromFile=argc==8;
        const uint64_t hz=std::stoull(argv[4]),origin=std::stoull(argv[5]);
        auto edge=[&](uint64_t n){return origin+(n*1000000000+hz-1)/hz;};
        std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);CHECK(file.good());
        mcu::CheckedFirmware image;image.library=argv[1];image.model="cortex-m4f";
        image.descriptor={std::istreambuf_iterator<char>(file),{}};
        auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
        std::weak_ptr<void> flashLease=flash,ramLease=ram;
        put32(*flash,0,0x2001f000);put32(*flash,4,0x101);put32(*flash,0x118,0x40000000);
        const uint8_t code[]={1,0x20,5,0x49,8,0x60,0x4a,0x68,0x8a,0x60,0x30,0xbf};
        std::copy(std::begin(code),std::end(code),flash->begin()+0x100);
        if(badWidth){(*flash)[0x106]=0x0a;(*flash)[0x107]=0x79;}
        image.memory={{0,flash,5},{0x20000000,ram,7}};flash.reset();ram.reset();
        if(fromFile){
            mcu::CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[7];
            options.format=std::wstring(argv[6])==L"elf-file"?mcu::CheckedFirmwareFile::Format::Elf:mcu::CheckedFirmwareFile::Format::Raw;
            image=mcu::loadCheckedFirmwareFile(options);flashLease=image.memory.front().owner;ramLease=image.memory.back().owner;
        }
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
        auto state=std::make_shared<DeviceState>();state->scheduler=&session.scheduler();
        session.components().registerFactory("checked",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::make_unique<Adapter>(state),session.scheduler());});
        session.components().registerFactory("v",[](const ComponentParams&){return std::make_unique<components::FixedVolt>(Pin{"p"},3.3,true);});
        session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
        session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
        const auto chip=session.addComponent("checked",{}),voltage=session.addComponent("v",{}),resistor=session.addComponent("r",{}),ground=session.addComponent("g",{});
        session.connectWire(chip,"IN",voltage,"p");session.connectWire(chip,"OUT",resistor,"p");session.connectWire(resistor,"n",ground,"p");
        auto* component=session.mcuComponentForTesting(chip);CHECK(component);
        {
            auto invalid=image;invalid.entryPoint=0x101;bool refused=false;
            try{component->validateCheckedFirmware(invalid);}catch(const std::invalid_argument&){refused=true;}
            CHECK(refused && !component->firmwareRunning() && !state->reads && !state->writes);
        }
        session.scheduler().setRealTimeRate(std::stod(argv[3]));
        if(origin)session.scheduler().runUntil(origin);
        session.scheduler().pause();session.scheduler().start();
        const auto identity=session.loadCheckedMcuFirmware(chip,std::move(image));
        CHECK(identity.sessionExecutionId && identity.runtimeInstanceId==component->runtimeInstanceId() && identity.launchGeneration);
        CHECK(component->firmwareRunning() && !component->arenaBridge().isOpen());
        CHECK(component->setCheckedIrq(0,true)==-EPERM && !flashLease.expired() && !ramLease.expired());
        session.scheduler().submitOwnerTask([&]{state->irqDuringRead=[&]{
            CHECK(component->setCheckedIrq(0,true)==0 && component->setCheckedIrq(0,false)==0);state->irqQueued=true;
        };}).get();
        session.scheduler().resume();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
        if(badWidth){
            while(component->firmwareRunning()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
            session.scheduler().submitOwnerTask([&]{CHECK(component->health()==PluginHealthStatus::Faulted && state->reads==0 && state->writes==1);}).get();
            CHECK(component->qemuLogs().find("32-bit module reads")!=std::string::npos);
            session.stopSimulation();CHECK(flashLease.expired() && ramLease.expired());
            std::cout<<"Checked full session: unsupportedWidth=refused health=faulted closed=1 leases=retired\n";return 0;
        }
        while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        session.scheduler().submitOwnerTask([&]{
            CHECK(state->reads==1 && state->writes==2 && state->echo==1 && state->output && state->irqQueued);
            if(state->writeAt!=edge(3) || state->readAt!=edge(4) || state->echoAt!=edge(5))
                std::cerr<<"checked session timing divergence: write="<<state->writeAt<<" expected="<<edge(3)
                         <<" read="<<state->readAt<<" expected="<<edge(4)
                         <<" echo="<<state->echoAt<<" expected="<<edge(5)<<'\n';
            CHECK(state->writeAt==edge(3) && state->readAt==edge(4) && state->echoAt==edge(5));
            CHECK(component->clockNs()==edge(5)-origin && component->firmwareRunning());
            CHECK(session.nodeVoltageOfPin(chip,"OUT")>3.0 && session.nodeVoltageOfPin(chip,"IN")>3.0);
        }).get();
        bool refused=false;try{session.loadCheckedMcuFirmware(chip,{});}catch(const std::exception&){refused=true;}CHECK(refused);
        // The real session command queue holds the Scheduler lock here.
        session.stopMcuFirmware(chip);CHECK(!component->firmwareRunning());
        CHECK(flashLease.expired() && ramLease.expired());
        std::atomic<bool> tail{false};
        session.scheduler().scheduleAt(edge(5)+1000,[&]{session.scheduler().pause();tail.store(true,std::memory_order_release);});
        session.scheduler().resume();
        while(!tail.load(std::memory_order_acquire)){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        session.stopSimulation();CHECK(state->reads==1 && state->writes==2);
        session.removeComponent(chip); // session policy requires a fully stopped graph
        std::cout<<"Checked full session: hz="<<hz<<" origin="<<origin<<" write="<<edge(3)<<" read="<<edge(4)<<" echo="<<edge(5)
                 <<" value=1 pins=3.3V arena=absent readIrq=deferred ownerStop=1 removed=1 staleCallbacks=0 leases=retired\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
