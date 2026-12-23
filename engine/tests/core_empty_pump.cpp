// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuScheduler.hpp"
#include "lqemu/chip_cpu.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <thread>
using namespace lasecsimul::mcu::lqemu;
using lasecsimul::simulation::Scheduler;
using lasecsimul::simulation::LockstepSync;
#define CHECK(x) do {if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
static void put32(std::vector<uint8_t>& b,size_t p,uint32_t n)
{for(unsigned i=0;i<4;++i)b.at(p+i)=static_cast<uint8_t>(n>>(8*i));}
int wmain(int argc,wchar_t** argv)
{
    try {
        CHECK(argc==7);
        std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);CHECK(file.good());
        std::vector<uint8_t> descriptor{std::istreambuf_iterator<char>(file),{}};
        LqChipCpuConfig config{};CHECK(lq_chip_cpu_config(descriptor.data(),descriptor.size(),&config));
        const auto origin=std::stoull(argv[4]);const std::wstring mode=argv[5];
        const bool settled=std::stoi(argv[6])!=0;
        CHECK(mode==L"observer" || mode==L"progress-stop" || mode==L"queued-stop");
        auto edge=[&](uint64_t n){return origin+(n*1000000000+config.reset_hz-1)/config.reset_hz;};
        Scheduler* self=nullptr;Scheduler scheduler(4,[&]{self->dirtySet().clear();return false;});self=&scheduler;
        scheduler.setRealTimeRate(std::stod(argv[3]));
        auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
        const std::weak_ptr<std::vector<uint8_t>> flashLease=flash,ramLease=ram;
        put32(*flash,0,0x2001f000);put32(*flash,4,0x101);
        const uint8_t code[]={1,0x30,0xfd,0xe7}; // adds r0,#1; branch to adds
        std::copy(std::begin(code),std::end(code),flash->begin()+0x100);
        std::promise<void> done;auto future=done.get_future();std::exception_ptr failure;bool finished=false;
        std::ostringstream trace;CheckedCpuScheduler* owner=nullptr;
        unsigned observations=0;std::shared_ptr<Scheduler::Timer> observer;
        auto observe=[&]{
            uint64_t r0=0,pc=0,cycles=0;unsigned bits=0;
            CHECK(owner->session().getReg(0,r0,bits)==0 && bits==32);
            CHECK(owner->session().getReg(15,pc,bits)==0 && bits==32);
            CHECK(owner->session().cycles(cycles)==0 && cycles==owner->result().cycles);
            CHECK(r0==(cycles+1)/2 && pc==(cycles%2?0x102:0x100));
            trace<<"o:"<<scheduler.nowNs()-origin<<':'<<cycles<<':'<<r0<<':'<<pc<<';';
            ++observations;
            if(observations<15)scheduler.setTimer(observer,edge(observations+1),LockstepSync::Quiet,observations+1);
        };
        observer=settled?Scheduler::makeSettledTimer(observe):Scheduler::makeTimer(observe);
        CheckedCpuScheduler driver(scheduler,argv[1],"cortex-m4f",descriptor,{
            [](uint32_t,unsigned,uint64_t)->CheckedCpuScheduler::Read{throw std::runtime_error("unexpected MMIO read");},
            [](uint32_t,uint32_t,unsigned,uint64_t){throw std::runtime_error("unexpected MMIO write");}
        },[&](const CheckedCpuScheduler::Result& result){
            try {
                if(result.exception)std::rethrow_exception(result.exception);
                CHECK(result.status==0 && result.cancelled && result.cycles==16 && result.instructions==16);
                CHECK(scheduler.nowNs()==edge(16));
                if(mode==L"observer")CHECK(observations==15);
                trace<<"stop:"<<scheduler.nowNs()-origin<<':'<<result.cycles<<';';
                const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                for(;;){const int s=owner->close();if(!s)break;CHECK(s==-EBUSY || s==-EAGAIN);CHECK(std::chrono::steady_clock::now()<until);std::this_thread::yield();}
                CHECK(flashLease.expired() && ramLease.expired());
            }catch(...){failure=std::current_exception();}
            finished=true;scheduler.pause();done.set_value();
        },4096,CheckedCpuScheduler::Inputs::Continuous,[&](uint64_t at){
            const auto n=owner->result().cycles;
            if(n && at==edge(n)) {
                trace<<"p:"<<at-origin<<':'<<n<<';';
                if(n==1 && mode==L"observer")scheduler.setTimer(observer,at,LockstepSync::Quiet,1);
                if(n==16){
                    if(mode==L"queued-stop")scheduler.scheduleAt(at,[&]{trace<<"queued;";CHECK(owner->requestStop());});
                    else CHECK(owner->requestStop());
                }
            }
        });owner=&driver;
        scheduler.scheduleAt(origin,[&]{try {
            CHECK(driver.start([&](CheckedCpuSession& cpu){
                CHECK(cpu.map(0,flash,5)==0 && cpu.map(0x20000000,ram,7)==0);
                flash.reset();ram.reset();const int s=cpu.reset(LQ_RESET_POWER);if(s)return s;return cpu.setReg(0,0);
            })==0);
        }catch(...){failure=std::current_exception();finished=true;scheduler.pause();done.set_value();}});
        scheduler.start();
        if(future.wait_for(std::chrono::seconds(20))!=std::future_status::ready){std::cerr<<"ordering timeout\n";std::_Exit(2);}
        scheduler.stop();CHECK(finished);if(failure)std::rethrow_exception(failure);
        std::cout<<"emptyPumpTrace="<<trace.str()<<" leases=retired\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
