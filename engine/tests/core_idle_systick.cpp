// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuScheduler.hpp"
#include "lqemu/chip_cpu.h"
#include <chrono>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <iostream>
#include <thread>
using namespace lasecsimul::mcu::lqemu;
using lasecsimul::simulation::Scheduler;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==6);const uint64_t origin=std::stoull(argv[5]);
    std::ifstream f(std::filesystem::path(argv[2]),std::ios::binary),code(std::filesystem::path(argv[3]),std::ios::binary);CHECK(f.good() && code.good());
    std::vector<uint8_t> descriptor{std::istreambuf_iterator<char>(f),{}};LqChipCpuConfig config{};CHECK(lq_chip_cpu_config(descriptor.data(),descriptor.size(),&config));
    auto rom=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(4096);
    code.read(reinterpret_cast<char*>(rom->data()),4096);CHECK(code.gcount()>0 && code.gcount()<4096);
    Scheduler scheduler(1,[]{return false;});std::unique_ptr<CheckedCpuScheduler> driver;std::exception_ptr failure;bool ended=false;
    std::vector<std::pair<uint32_t,uint64_t>> writes;
    auto retire=[&]{if(!driver)return;const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        for(;;){const int s=driver->abort();if(!s)break;CHECK((s==-EAGAIN || s==-EBUSY) && std::chrono::steady_clock::now()<end);std::this_thread::sleep_for(std::chrono::milliseconds(1));}driver.reset();};
    struct Cleanup {std::function<void()> action;~Cleanup(){try{action();}catch(const std::exception& e){std::cerr<<"native idle cleanup failed: "<<e.what()<<'\n';}}} cleanup{[&]{if(driver && scheduler.hasOwnerWorker()){scheduler.pause();scheduler.submitOwnerTask(retire).get();}}};
    scheduler.setRealTimeRate(std::stod(argv[4]));if(origin)scheduler.runUntil(origin);scheduler.pause();scheduler.start();
    scheduler.submitOwnerTask([&]{driver=std::make_unique<CheckedCpuScheduler>(scheduler,argv[1],"cortex-m4f",descriptor,
        CheckedCpuScheduler::Board{
            [](uint32_t,unsigned,uint64_t)->CheckedCpuScheduler::Read{throw std::runtime_error("unexpected read");},
            [&](uint32_t address,uint32_t value,unsigned size,uint64_t at){CHECK(address==0x40000000 && size==4 && value==writes.size()+1 && at==scheduler.nowNs());writes.emplace_back(value,at-origin);}},
        [&](const CheckedCpuScheduler::Result& result){ended=true;failure=result.exception;scheduler.pause();},4096,CheckedCpuScheduler::Inputs::Continuous,std::function<void(uint64_t)>{},true);
        CHECK(driver->start([&](CheckedCpuSession& cpu){int s=cpu.map(0,rom,5);if(s)return s;s=cpu.map(0x20000000,ram,7);if(s)return s;s=cpu.mapMmio(0x40000000,4,3);return s?s:cpu.reset(LQ_RESET_POWER);})==0);
    }).get();
    scheduler.scheduleAt(origin+2000000,[&]{scheduler.pause();});scheduler.resume();const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(15);
    while(!scheduler.isPaused()){CHECK(std::chrono::steady_clock::now()<end);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    scheduler.submitOwnerTask([&]{std::exception_ptr validation;try{
        if(failure)std::rethrow_exception(failure);CHECK(!ended && writes.size()==199);uint32_t count=0,exception=0;std::memcpy(&count,ram->data(),4);std::memcpy(&exception,ram->data()+4,4);CHECK(count==199 && exception==15);
        // Retained ptimer policy: initial zero-count reload consumes one
        // separately rounded tick; subsequent reloads include the wrap tick.
        // This oracle uses the pinned native model's FP32-ns contract, not
        // the new deadline query, and checks every observed ISR write edge.
        const uint64_t periodFp=(uint64_t(1000000000)<<32)/config.reset_hz,reload=config.reset_hz/100000-1;
        const uint64_t firstNs=(periodFp>>32)+((reload*periodFp)>>32),periodNs=((reload+1)*periodFp)>>32;
        for(size_t i=0;i<writes.size();++i){const uint64_t due=7ULL*1000000000/config.reset_hz+firstNs+i*periodNs;
            const uint64_t irqCycle=(due*config.reset_hz+999999999)/1000000000;
            const uint64_t observed=((irqCycle+8)*1000000000+config.reset_hz-1)/config.reset_hz;
            CHECK(writes[i].second==observed);}
    }catch(...){validation=std::current_exception();}retire();if(validation)std::rethrow_exception(validation);}).get();scheduler.stop();
    std::cout<<"nativeIdleEdges=";for(const auto& [count,at]:writes)std::cout<<count<<"@"<<at<<",";std::cout<<"\nnativeIdle hz="<<config.reset_hz<<" origin="<<origin<<" irq=199 systick=100k model=fp32-ns cleanup=joined\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
