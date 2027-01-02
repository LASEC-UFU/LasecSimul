// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedStm32HalTrace.hpp"
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==7);const uint64_t origin=std::stoull(argv[5]);const std::wstring mode=argv[6];
    const bool partial=mode==L"bad-flash-byte",bad=partial || mode==L"bad-flash" || mode==L"bad-vos",stop=mode==L"stop";
    const char* env=std::getenv("LASECSIMUL_LQEMU_CLOCK");const bool unsupported=mode==L"unsupported" || !env || std::string(env)!="rational";
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(file);
    auto adapter=std::make_unique<TracedAdapter>(image.descriptor);auto* trace=adapter.get();CHECK(adapter->memoryRegions().size()==10 && adapter->pinMap().size()==36);
    uint8_t* ram=nullptr;std::weak_ptr<void> lease;for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);lease=m.owner;}CHECK(ram);
    auto word=[&](unsigned i){uint32_t v;std::memcpy(&v,ram+4*i,4);return v;};
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    session.components().registerFactory("hal",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("hal-peer",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::make_unique<TracedAdapter>(image.descriptor),session.scheduler());});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    session.components().registerFactory("v",[](const ComponentParams&){return std::make_unique<components::FixedVolt>(Pin{"p"},3.3,true);});
    const auto chip=session.addComponent("hal",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{}),v=session.addComponent("v",{});
    const auto peer=session.addComponent("hal-peer",{});
    session.connectWire(chip,"PC13",r,"p");session.connectWire(r,"n",g,"p");session.connectWire(chip,"PA0",v,"p");auto* component=session.mcuComponentForTesting(chip);
    std::vector<std::pair<uint64_t,bool>> edges;bool level=false;uint64_t version=0;std::shared_ptr<simulation::Scheduler::Timer> sampler;
    sampler=simulation::Scheduler::makeSettledTimer([&]{const auto at=session.scheduler().nowNs();const double voltage=session.nodeVoltageOfPin(chip,"PC13");CHECK(voltage<0.1 || voltage>3.0);const bool high=voltage>3.0;
        if(high!=level){edges.emplace_back(at-origin,high);level=high;}if(at<origin+10000000)session.scheduler().setTimer(sampler,at+1000,simulation::LockstepSync::Quiet,++version);});
    session.scheduler().setRealTimeRate(std::stod(argv[4]));if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
    bool sharedRefused=false;
    try{session.loadCheckedMcuFirmwareGroup({{chip,image},{peer,image}});}catch(const std::exception& error){sharedRefused=std::string(error.what()).find("clock changes")!=std::string::npos;}
    CHECK(sharedRefused && !component->firmwareRunning());
    bool refused=false;try{session.loadCheckedMcuFirmware(chip,std::move(image));}catch(const std::exception& e){if(!unsupported)std::cerr<<e.what()<<'\n';refused=true;}
    if(unsupported){CHECK(refused);session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked F411 HAL: startup=unsupported leases=retired\n";return 0;}CHECK(!refused);
    session.scheduler().setTimer(sampler,origin,simulation::LockstepSync::Quiet,++version);session.scheduler().scheduleAt(origin+(stop?500000:10000000),[&]{session.scheduler().pause();});session.scheduler().resume();
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
    auto paused=[&]{while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}};paused();
    session.scheduler().submitOwnerTask([&]{
        if(bad){const std::string error=mode==L"bad-gpio-byte"?"checked MCU requires settled 32-bit module writes":mode==L"bad-flash-byte"?"unsupported checked FLASH/PWR clock change":"FLASH latency/VOS excludes RCC clock plan";
            CHECK(!component->firmwareRunning() && component->health()==PluginHealthStatus::Faulted && component->qemuLogs().find(error)!=std::string::npos && lease.expired());
            if(partial){CHECK(trace->changes.size()==1 && trace->changes[0].hz==100000000 && trace->flash()==0x703 && trace->power()==0xc000);}else CHECK(trace->changes.empty());return;}
        if(!component->firmwareRunning())throw std::runtime_error(component->qemuLogs());
        CHECK(word(0)==0x411ce641 && word(1)==0x01080600 && !word(2) && !word(3) && !word(4));
        const auto diagnostics=component->qemuLogs();auto count=[&](const char* key){const auto at=diagnostics.find(key);CHECK(at!=std::string::npos);return std::stoull(diagnostics.substr(at+std::strlen(key)));};
        CHECK(count("futureReadReceipts=")==0 && count("committedFutureReadReceipts=")==0);
        CHECK(word(5)==100000000 && word(6)==100000000 && word(7)==50000000 && word(8)==100000000 && word(9)==1);
        CHECK(trace->changes.size()==1 && trace->changes[0].hz==100000000);
        if(stop){CHECK(!word(12));component->stopFirmware();CHECK(lease.expired());return;}
        CHECK(trace->flash()==0x703 && trace->power()==0xc000 && trace->cfgr()==0x100a);
        CHECK(word(12)==0x5a && word(11)>=word(10)+8 && edges.size()==4 && !level);
        std::cout<<"halRam=";for(unsigned i=0;i<13;++i)std::cout<<word(i)<<",";
        std::cout<<"\nhalEdges=";for(const auto& [at,high]:edges)std::cout<<high<<"@"<<at<<",";
        std::cout<<"\nhalWrites=";for(const auto& w:trace->writes)std::cout<<static_cast<unsigned>(w.kind)<<":"<<w.index<<":"<<w.offset<<":"<<w.value<<":"<<w.size<<"@"<<w.at-origin<<",";
        std::cout<<"\nhalControl="<<trace->flash()<<","<<trace->power()<<","<<trace->cfgr()<<",\n";
        std::cout<<"halClock=";for(const auto& c:trace->changes)std::cout<<c.hz<<"@"<<c.at-origin<<",";std::cout<<"\n";
    }).get();
    if(stop){const auto count=trace->writes.size();session.scheduler().scheduleAt(origin+10000000,[&]{session.scheduler().pause();});session.scheduler().resume();paused();session.scheduler().submitOwnerTask([&]{CHECK(trace->writes.size()==count && lease.expired() && trace->next(origin+10000000)==UINT64_MAX);}).get();}
    session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked F411 HAL: "<<(bad?"guard=refused":stop?"stop=1 callbacks=inert":"realCube=1 gpio=circuit tick=HAL sharedClock=refused")<<" leases=retired\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
