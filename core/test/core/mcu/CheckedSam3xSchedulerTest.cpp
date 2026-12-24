// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/CheckedFirmwareLoader.hpp"
#include "mcu/lqemu/CheckedCpuScheduler.hpp"
#include "lqemu/chip_cpu.h"
#include <cerrno>
#include <chrono>
#include <cstring>
#include <future>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <thread>
using namespace lasecsimul::mcu;
using namespace lasecsimul::mcu::lqemu;
using lasecsimul::simulation::Scheduler;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==8);const uint64_t origin=std::stoull(argv[5]);const bool planned=std::stoi(argv[6])!=0;
    CHECK(std::wstring(argv[7])==L"irq44");
    CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];
    auto image=loadCheckedFirmwareFile(options);CHECK(image.model=="cortex-m3");
    LqChipCpuConfig config{};CHECK(lq_chip_cpu_config(image.descriptor.data(),image.descriptor.size(),&config));
    uint8_t* ram=nullptr;std::vector<std::weak_ptr<void>> leases;
    for(const auto& map:image.memory){if(map.base==0x20070000)ram=static_cast<uint8_t*>(map.host);leases.push_back(map.owner);}
    CHECK(ram);auto word=[&](unsigned n){uint32_t v;std::memcpy(&v,ram+n*4,4);return v;};
    Scheduler* self=nullptr;Scheduler scheduler(4,[&]{self->dirtySet().clear();return false;});self=&scheduler;
    scheduler.setRealTimeRate(std::stod(argv[4]));
    CheckedCpuScheduler* owner=nullptr;bool pending=false,finished=false;unsigned writes=0;
    std::ostringstream trace;std::promise<void> done;auto future=done.get_future();std::exception_ptr failure;
    const uint64_t irqAt=origin+100000;
    CheckedCpuScheduler driver(scheduler,argv[1],image.model,image.descriptor,{
        [](uint32_t,unsigned,uint64_t)->CheckedCpuScheduler::Read{throw std::runtime_error("unexpected host read");},
        [&](uint32_t address,uint32_t value,unsigned size,uint64_t at){
            CHECK(address==0x50000000 && size==4 && at==scheduler.nowNs() && at>=irqAt && value==(writes?15u:60u));
            if(!writes)CHECK(owner->session().setIrq(44,false)==0);
            trace<<value<<'@'<<at-origin<<';';++writes;
        },
        [&](uint64_t at){
            if(pending){CHECK(at>=irqAt && owner->session().setIrq(44,true)==0);pending=false;}
        }
    },[&](const CheckedCpuScheduler::Result& result){
        try{
            if(result.exception)std::rethrow_exception(result.exception);
            CHECK(!result.status && !result.cancelled && result.stop==LQ_STOP_BREAKPOINT && writes==2 && result.instructions==51);
            CHECK(((word(0)>>4)&0xfff)==0xc23 && !(word(1)&0x00f00000) && word(2)==0xa0 && word(3)==60 && word(4)==1 && word(5)==15);
            trace<<"stop@"<<scheduler.nowNs()-origin<<":"<<result.cycles<<":"<<result.instructions<<';';
        }catch(...){failure=std::current_exception();}
        try{
            const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(8);
            for(;;){const int status=owner->close();if(!status)break;CHECK(status==-EAGAIN || status==-EBUSY);CHECK(std::chrono::steady_clock::now()<end);std::this_thread::yield();}
            for(const auto& lease:leases)CHECK(lease.expired());
        }catch(...){if(!failure)failure=std::current_exception();}
        finished=true;scheduler.pause();done.set_value();
    },4096,CheckedCpuScheduler::Inputs::Continuous,{},planned);owner=&driver;
    scheduler.scheduleAt(origin,[&]{try{
        CHECK(driver.start([&](CheckedCpuSession& cpu){
            for(const auto& map:image.memory)CHECK(cpu.mapStorage(map.base,map.size,map.host,map.owner,map.access)==0);
            image.memory.clear();CHECK(cpu.mapMmio(0x50000000,4,3)==0);
            CHECK(cpu.reset(LQ_RESET_POWER)==0 && cpu.breakpoint(0x80300,true)==0);return 0;
        })==0);
    }catch(...){failure=std::current_exception();finished=true;scheduler.pause();done.set_value();}});
    scheduler.scheduleAt(irqAt,[&]{pending=true;driver.wakeForInput();});
    scheduler.start();
    if(future.wait_for(std::chrono::seconds(20))!=std::future_status::ready){std::cerr<<"M3 Scheduler timeout\n";std::_Exit(2);}
    scheduler.stop();CHECK(finished);if(failure)std::rethrow_exception(failure);CHECK(!driver.requestStop());
    std::cout<<"SAM3X SCHEDULER hz="<<config.reset_hz<<" idle="<<planned<<" origin="<<origin<<" irq=44 systick=15 maps=retired trace="<<trace.str()<<'\n';return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
