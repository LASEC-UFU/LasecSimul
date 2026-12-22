// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedStm32HalIoTrace.hpp"
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==7);const uint64_t origin=std::stoull(argv[5]);const std::wstring mode=argv[6];
    const bool stop=mode==L"stop",disconnected=mode==L"disconnected",wrong=mode==L"wrong";
    const char* env=std::getenv("LASECSIMUL_LQEMU_CLOCK");const bool unsupported=!env || std::string(env)!="rational";
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(file);
    auto adapter=std::make_unique<TracedAdapter>(image.descriptor);auto* trace=adapter.get();CHECK(adapter->memoryRegions().size()==13 && adapter->pinMap().size()==36);
    uint8_t* ram=nullptr;std::weak_ptr<void> lease;for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);lease=m.owner;}CHECK(ram);
    auto word=[&](unsigned i){uint32_t v;std::memcpy(&v,ram+4*i,4);return v;};
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    session.components().registerFactory("hal",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto chip=session.addComponent("hal",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
    session.connectWire(chip,"PA2",r,"p");session.connectWire(r,"n",g,"p");
    if(!disconnected)session.connectWire(chip,"PA2",chip,"PA3");auto* component=session.mcuComponentForTesting(chip);
    std::vector<std::pair<uint64_t,bool>> edges;bool level=false;uint64_t version=0;std::shared_ptr<simulation::Scheduler::Timer> sampler;
    sampler=simulation::Scheduler::makeSettledTimer([&]{const auto at=session.scheduler().nowNs();const double voltage=session.nodeVoltageOfPin(chip,"PA2");CHECK(voltage<0.1 || voltage>3.0);const bool high=voltage>3.0;
        if(high!=level){edges.emplace_back(at-origin,high);level=high;}if(at<origin+200000)session.scheduler().setTimer(sampler,at+5,simulation::LockstepSync::Quiet,++version);});
    session.scheduler().setRealTimeRate(std::stod(argv[4]));if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
    bool refused=false;try{session.loadCheckedMcuFirmware(chip,std::move(image));}catch(const std::exception& e){if(!unsupported)std::cerr<<e.what()<<'\n';refused=true;}
    if(unsupported){CHECK(refused);session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked F411 HAL DMA: startup=unsupported leases=retired\n";return 0;}CHECK(!refused);
    session.scheduler().setTimer(sampler,origin,simulation::LockstepSync::Quiet,++version);session.scheduler().scheduleAt(origin+(stop?80000:1000000),[&]{session.scheduler().pause();});session.scheduler().resume();
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
    auto paused=[&]{while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}};paused();
    session.scheduler().submitOwnerTask([&]{
        if(!component->firmwareRunning())throw std::runtime_error(component->qemuLogs());
        CHECK(word(0)==0x411ce641 && word(1)==0x01080600);
        for(unsigned i=2;i<=4;++i)CHECK(!word(i));for(unsigned i=9;i<=12;++i)CHECK(!word(i));
        CHECK(word(5)==100000000 && word(6)==100000000 && word(7)==50000000 && word(8)==100000000);
        CHECK(trace->changes.size()==1 && trace->changes[0].hz==100000000);
        if(stop){CHECK(!word(19) && word(16)<5 && !word(14));CHECK(!edges.empty() && !trace->invalidations.empty());component->stopFirmware();CHECK(lease.expired());return;}
        CHECK(!word(13) && !word(15) && word(16)==5 && !word(17) && word(19)==0x5a);
        CHECK(!word(28) && !word(29));if(disconnected || wrong){CHECK(!word(14));for(unsigned i=20;i<28;++i)CHECK(!word(i));}
        else {CHECK(word(14)==1);const unsigned expected[]={0x55,0xaa,0,0xff,0x81,0x7e,0x42,0x24};for(unsigned i=0;i<8;++i)CHECK(word(20+i)==expected[i]);}
        CHECK(word(30)==(wrong?0u:1u) && word(31)==(disconnected || wrong?0u:1u) && word(32)==(wrong?0u:1u));CHECK(word(34)==(disconnected || wrong?8u:0u) && word(35)==(wrong?8u:0u));
        for(const auto& w:trace->writes)CHECK(w.kind!=ModuleKind::Usart || w.offset!=4);
        CHECK(trace->flash()==0x703 && trace->power()==0xc000 && trace->cfgr()==0x100a);
        std::cout<<"ioRam=";for(unsigned i=0;i<36;++i)std::cout<<word(i)<<",";
        std::cout<<"\nioEdges=";for(const auto& [at,high]:edges)std::cout<<high<<"@"<<at<<",";
        std::cout<<"\nioWrites=";for(const auto& w:trace->writes)std::cout<<static_cast<unsigned>(w.kind)<<":"<<w.index<<":"<<w.offset<<":"<<w.value<<":"<<w.size<<"@"<<w.at-origin<<",";
        std::cout<<"\nioReads=";for(const auto& w:trace->reads)std::cout<<static_cast<unsigned>(w.kind)<<":"<<w.index<<":"<<w.offset<<":"<<w.value<<":"<<w.size<<"@"<<w.at-origin<<",";
        std::cout<<"\nioIrqs=";for(const auto& [line,high,at]:trace->irqs)std::cout<<line<<":"<<high<<"@"<<at-origin<<",";
        std::cout<<"\nioInvalidations=";for(const auto& range:trace->invalidations)std::cout<<range.address<<":"<<range.size<<",";
        std::cout<<"\nioClock=";for(const auto& c:trace->changes)std::cout<<c.hz<<"@"<<c.at-origin<<",";std::cout<<"\n";
    }).get();
    if(stop){const auto count=trace->writes.size(),irqs=trace->irqs.size(),ranges=trace->invalidations.size();session.scheduler().scheduleAt(origin+1000000,[&]{session.scheduler().pause();});session.scheduler().resume();paused();session.scheduler().submitOwnerTask([&]{CHECK(trace->writes.size()==count && trace->irqs.size()==irqs && trace->invalidations.size()==ranges && lease.expired() && trace->next(origin+1000000)==UINT64_MAX && trace->noWakeups(origin+1000000));}).get();}
    session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked F411 HAL DMA: "<<(stop?"stop=1 callbacks=inert":wrong?"channel=unmatched":disconnected?"rx=disconnected timer=HAL":"uart=DMA circuit=1 timer=HAL")<<" leases=retired\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
