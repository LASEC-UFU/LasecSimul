// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuScheduler.hpp"
#include "lqemu/chip_cpu.h"
#include <algorithm>
#include <chrono>
#include <cerrno>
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
        const bool foreign=mode.starts_with(L"external-");
        const bool admission=mode==L"external-admission",readStop=mode==L"external-read",idleStop=mode==L"external-idle";
        CHECK(mode==L"observer" || mode==L"progress-stop" || mode==L"queued-stop" ||
              mode==L"external-stop" || admission || readStop || idleStop);
        auto edge=[&](uint64_t n){return origin+(n*1000000000+config.reset_hz-1)/config.reset_hz;};
        const uint64_t expectedCycles=admission?0:(readStop || idleStop)?1:16;
        const uint64_t stopAt=edge(idleStop?8:expectedCycles);
        Scheduler* self=nullptr;Scheduler scheduler(4,[&]{self->dirtySet().clear();return false;});self=&scheduler;
        scheduler.setRealTimeRate(std::stod(argv[3]));
        scheduler.setProfilingEnabled(true);
        auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
        const std::weak_ptr<std::vector<uint8_t>> flashLease=flash,ramLease=ram;
        put32(*flash,0,0x2001f000);put32(*flash,4,0x101);
        const uint8_t code[]={1,0x30,0xfd,0xe7}; // adds r0,#1; branch to adds
        std::copy(std::begin(code),std::end(code),flash->begin()+0x100);
        if(readStop){(*flash)[0x100]=8;(*flash)[0x101]=0x68;} // ldr r0,[r1]
        if(idleStop){(*flash)[0x100]=0x30;(*flash)[0x101]=0xbf;} // WFI
        std::promise<void> done;auto future=done.get_future();std::exception_ptr failure;bool finished=false;
        std::promise<void> foreignReady,foreignAck;auto ready=foreignReady.get_future(),ack=foreignAck.get_future();
        unsigned foreignRequests=0;uint32_t receipt=0;
        std::ostringstream trace;CheckedCpuScheduler* owner=nullptr;
        auto stopFromForeign=[&]{
            foreignReady.set_value();CHECK(ack.wait_for(std::chrono::seconds(5))==std::future_status::ready);
            ack.get();CHECK(foreignRequests==2);trace<<"external;";
        };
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
            [&](uint32_t a,unsigned s,uint64_t at)->CheckedCpuScheduler::Read{
                CHECK(readStop && a==0x40000000 && s==4 && at==edge(1) && scheduler.nowNs()==at);
                trace<<"read;";stopFromForeign();
                return {42,[&]{CHECK(scheduler.nowNs()==edge(1) && receipt==0);receipt=42;trace<<"commit;";}};
            },
            [](uint32_t,uint32_t,unsigned,uint64_t){throw std::runtime_error("unexpected MMIO write");}
        },[&](const CheckedCpuScheduler::Result& result){
            try {
                if(result.exception)std::rethrow_exception(result.exception);
                CHECK(result.status==0 && result.cancelled && result.cycles==expectedCycles && result.instructions==expectedCycles);
                CHECK(scheduler.nowNs()==stopAt);
                if(mode==L"observer")CHECK(observations==15);
                if(foreign)CHECK(foreignRequests==2);
                if(readStop){uint64_t r0=0;unsigned bits=0;CHECK(receipt==42 && owner->session().getReg(0,r0,bits)==0 && r0==42 && bits==32);}
                if(idleStop)CHECK(result.hasStop && result.stop==LQ_STOP_SLEEP);
                trace<<"stop:"<<scheduler.nowNs()-origin<<':'<<result.cycles<<';';
            }catch(...){failure=std::current_exception();}
            // Even an oracle failure must retire native state on its owner.
            try {
                const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                for(;;){const int s=owner->close();if(!s)break;CHECK(s==-EBUSY || s==-EAGAIN);CHECK(std::chrono::steady_clock::now()<until);std::this_thread::yield();}
                CHECK(flashLease.expired() && ramLease.expired());
            }catch(...){if(!failure)failure=std::current_exception();}
            finished=true;scheduler.pause();done.set_value();
        },4096,CheckedCpuScheduler::Inputs::Continuous,[&](uint64_t at){
            const auto n=owner->result().cycles;
            if(n && at==edge(n)) {
                trace<<"p:"<<at-origin<<':'<<n<<';';
                if(n==1 && mode==L"observer")scheduler.setTimer(observer,at,LockstepSync::Quiet,1);
                if(n==16){
                    if(mode==L"queued-stop")scheduler.scheduleAt(at,[&]{trace<<"queued;";CHECK(owner->requestStop());});
                    else if(mode==L"external-stop")stopFromForeign();
                    else CHECK(owner->requestStop());
                }
            }
        },idleStop);owner=&driver;
        std::jthread requester;
        if(foreign)requester=std::jthread([&](std::stop_token stop){
            while(ready.wait_for(std::chrono::milliseconds(5))!=std::future_status::ready)if(stop.stop_requested())return;
            try {
                uint64_t untouched=123;unsigned bits=777;
                CHECK(owner->session().getReg(0,untouched,bits)==-EPERM && untouched==123 && bits==777);
                for(unsigned i=0;i<2;++i){CHECK(owner->requestStop());++foreignRequests;}
                foreignAck.set_value();
            }catch(...){foreignAck.set_exception(std::current_exception());}
        });
        scheduler.scheduleAt(origin,[&]{try {
            CHECK(driver.start([&](CheckedCpuSession& cpu){
                CHECK(cpu.map(0,flash,5)==0 && cpu.map(0x20000000,ram,7)==0);
                if(readStop)CHECK(cpu.mapMmio(0x40000000,4,3)==0);
                flash.reset();ram.reset();const int s=cpu.reset(LQ_RESET_POWER);if(s)return s;
                CHECK(cpu.setReg(0,0)==0);if(readStop)CHECK(cpu.setReg(1,0x40000000)==0);
                if(admission)stopFromForeign();return 0;
            })==0);
            if(idleStop)scheduler.scheduleAt(edge(8),[&]{
                CHECK(owner->defersIdleIrq() && owner->result().cycles==1);trace<<"sleep;";stopFromForeign();
            });
        }catch(...){failure=std::current_exception();finished=true;scheduler.pause();done.set_value();}});
        scheduler.start();
        if(future.wait_for(std::chrono::seconds(20))!=std::future_status::ready){std::cerr<<"ordering timeout\n";std::_Exit(2);}
        scheduler.stop();if(requester.joinable()){requester.request_stop();requester.join();}
        CHECK(finished);if(failure)std::rethrow_exception(failure);CHECK(!driver.requestStop());
        const auto metrics=scheduler.metrics();
        std::cout<<"emptyPumpMetrics events="<<metrics.eventsProcessed<<" steps="<<metrics.timeSteps<<'\n';
        std::cout<<"emptyPumpTrace="<<trace.str()<<" leases=retired\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
