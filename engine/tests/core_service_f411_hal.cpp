// Real HAL, clocked native service and resident owner in the circuit.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedStm32HalTrace.hpp"
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==8);const uint64_t initialOrigin=std::stoull(argv[5]);const unsigned rounds=static_cast<unsigned>(std::stoul(argv[6]));
    const bool missing=std::wstring(argv[7])==L"missing";
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    auto profile=mcu::loadCheckedFirmwareFile(file);const auto descriptor=profile.descriptor;profile={};
    auto adapter=std::make_unique<TracedAdapter>(descriptor);auto* trace=adapter.get();
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    session.components().registerFactory("hal",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    session.components().registerFactory("v",[](const ComponentParams&){return std::make_unique<components::FixedVolt>(Pin{"p"},3.3,true);});
    const auto chip=session.addComponent("hal",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{}),v=session.addComponent("v",{});
    session.connectWire(chip,"PC13",r,"p");session.connectWire(r,"n",g,"p");session.connectWire(chip,"PA0",v,"p");auto* component=session.mcuComponentForTesting(chip);
    session.scheduler().setRealTimeRate(std::stod(argv[4]));std::thread::id owner;uint64_t execution=0;
    for(unsigned round=0;round<rounds;++round){
        if(!round && initialOrigin)session.scheduler().runUntil(initialOrigin);
        const auto origin=session.scheduler().nowNs();CHECK(!round || origin==0);
        session.scheduler().pause();session.scheduler().start();const auto current=session.runtimeState().sessionExecutionId;CHECK(current && current!=execution);execution=current;
        session.scheduler().submitOwnerTask([&]{if(!round)owner=std::this_thread::get_id();CHECK(owner==std::this_thread::get_id());trace->writes.clear();trace->changes.clear();trace->ready.clear();}).get();
        auto image=mcu::loadCheckedFirmwareFile(file);uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& map:image.memory)if(map.base==0x20000000){ram=static_cast<uint8_t*>(map.host);lease=map.owner;}CHECK(ram);
        if(missing){for(unsigned attempt=0;attempt<2;++attempt){bool refused=false;
            try{session.loadCheckedMcuFirmwareGroup({{chip,image}});}catch(const std::exception& e){refused=std::string(e.what()).find("single-core clock capability")!=std::string::npos;}
            CHECK(refused && !component->firmwareRunning());}
            image={};
            // The future becomes ready before the worker destroys the failed
            // task's captured image. Observe retirement after an owner barrier.
            session.scheduler().submitOwnerTask([]{}).get();CHECK(lease.expired());
            session.stopSimulation();session.shutdown();std::cout<<"serviceHal missingClock=refused repeatPreflight=2 nativeUnstarted=1\n";return 0;}
        const auto identities=session.loadCheckedMcuFirmwareGroup({{chip,std::move(image)}});CHECK(identities.size()==1 && component->firmwareRunning());
        auto word=[&](unsigned i){uint32_t value;std::memcpy(&value,ram+4*i,4);return value;};
        std::vector<std::pair<uint64_t,bool>> edges;bool level=false;uint64_t version=0;std::shared_ptr<simulation::Scheduler::Timer> sampler;
        sampler=simulation::Scheduler::makeSettledTimer([&]{const auto at=session.scheduler().nowNs();const double voltage=session.nodeVoltageOfPin(chip,"PC13");CHECK(voltage<0.1 || voltage>3.0);const bool high=voltage>3.0;
            if(high!=level){edges.emplace_back(at-origin,high);level=high;}if(at<origin+10000000)session.scheduler().setTimer(sampler,at+1000,simulation::LockstepSync::Quiet,++version);});
        session.scheduler().setTimer(sampler,origin,simulation::LockstepSync::Quiet,++version);
        session.scheduler().scheduleAt(origin+10000000,[&]{session.scheduler().pause();});session.scheduler().resume();
        const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(90);
        while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<end);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        session.scheduler().submitOwnerTask([&]{
            if(!component->firmwareRunning())throw std::runtime_error(component->qemuLogs());
            CHECK(word(0)==0x411ce641 && word(1)==0x01080600 && !word(2) && !word(3) && !word(4));
            CHECK(word(5)==100000000 && word(6)==100000000 && word(7)==50000000 && word(8)==100000000 && word(9)==1);
            CHECK(trace->changes.size()==1 && trace->changes[0].hz==100000000 && trace->flash()==0x703 && trace->power()==0xc000 && trace->cfgr()==0x100a);
            CHECK(word(12)==0x5a && word(11)>=word(10)+8 && edges.size()==4 && !level);
            std::cout<<"halRam=";for(unsigned i=0;i<13;++i)std::cout<<word(i)<<",";
            std::cout<<"\nhalEdges=";for(const auto& [at,high]:edges)std::cout<<high<<"@"<<at<<",";
            std::cout<<"\nhalWrites=";for(const auto& w:trace->writes)std::cout<<static_cast<unsigned>(w.kind)<<":"<<w.index<<":"<<w.offset<<":"<<w.value<<":"<<w.size<<"@"<<w.at-origin<<",";
            std::cout<<"\nhalControl="<<trace->flash()<<","<<trace->power()<<","<<trace->cfgr()<<",\n";
            std::cout<<"halClock=";for(const auto& c:trace->changes)std::cout<<c.hz<<"@"<<c.at-origin<<",";std::cout<<"\n";
        }).get();
        session.stopSimulation();CHECK(lease.expired() && !component->firmwareRunning() && !session.scheduler().isRunning() && session.scheduler().hasOwnerWorker() && !session.scheduler().pendingEventCount());
        session.scheduler().submitOwnerTask([&]{CHECK(owner==std::this_thread::get_id());}).get();
        std::cout<<"serviceHal round="<<round<<" execution="<<execution<<" origin="<<origin<<" owner=retained lease=retired\n";
    }
    session.shutdown();CHECK(!session.scheduler().hasOwnerWorker());std::cout<<"serviceHal rounds="<<rounds<<" physicalClock=100MHz stopStart=retained shutdown=joined\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
