// Native WFI/SysTick/NVIC in two cores under the real Core Scheduler.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuScheduler.hpp"
#include "lqemu/chip_cpu.h"
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iostream>
#include <thread>
using namespace lasecsimul::mcu::lqemu;
using namespace lasecsimul::simulation;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F> static void complete(F operation)
{
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    for(;;){int status=operation();if(!status)return;CHECK(status==-EAGAIN);CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
}
static void put32(std::vector<uint8_t>& data,unsigned at,uint32_t value)
{for(unsigned i=0;i<4;++i)data[at+i]=static_cast<uint8_t>(value>>(8*i));}
static void put16(std::vector<uint8_t>& data,unsigned at,uint16_t value)
{data[at]=static_cast<uint8_t>(value);data[at+1]=static_cast<uint8_t>(value>>8);}
int wmain(int argc,wchar_t** argv)
{
    try {
        CHECK(argc==5);std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);
        std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(file)),{});LqChipCpuConfig config{};
        CHECK(lq_chip_cpu_config(descriptor.data(),descriptor.size(),&config));
        const std::wstring mode=argv[4];const bool peer=mode==L"peer-systick" || mode==L"peer-external";
        const bool systick=mode==L"systick" || mode==L"peer-systick",external=mode==L"external" || mode==L"peer-external";
        const bool cancel=mode==L"cancel",timerCancel=mode==L"timer-cancel";CHECK(systick || external || cancel || timerCancel);
        const auto duration=[&](uint64_t cycles){return (cycles*1000000000+config.reset_hz-1)/config.reset_hz;};
        Scheduler *self=nullptr;Scheduler scheduler(8,[&]{self->dirtySet().clear();return false;});self=&scheduler;scheduler.setRealTimeRate(std::stod(argv[3]));
        auto service=std::make_shared<CheckedCpuService>(argv[1],std::vector<CheckedCpuService::Core>{{"cortex-m4f",descriptor},{"cortex-m4f",descriptor}});
        std::array<std::unique_ptr<CheckedCpuScheduler>,2> drivers;std::array<std::weak_ptr<std::vector<uint8_t>>,4> leases;
        const bool planned=std::getenv("LASECSIMUL_TEST_PLANNED_IDLE")!=nullptr;
        const bool expectedStall=std::getenv("LASECSIMUL_TEST_EXPECT_NATIVE_STALL")!=nullptr;
        CHECK(!expectedStall || (systick && !peer));
        std::array<unsigned,2> writes{};std::array<uint64_t,2> cycles{};unsigned stopped=0,round=0,sessions=0,plannedQueries=0;uint64_t origin=0,rejoins=0,globalSamples=0,plannedSamples=0;LqClock lastGlobal{};LqTime nativeOriginPs=0;bool finished=false;
        std::string trace,all;std::promise<void> done;auto future=done.get_future();std::exception_ptr failure;
        auto finish=[&]{if(finished)return;finished=true;scheduler.pause();done.set_value();};
        auto guard=[&](auto action){return [&,action]{if(finished)return;try{action();}catch(...){failure=std::current_exception();finish();}};};
        std::function<void()> begin;
        begin=[&]{
            drivers={};writes={};cycles={};stopped=0;origin=scheduler.nowNs();trace.clear();++round;
            auto epoch=CheckedCpuScheduler::serviceEpoch(scheduler,service);
            for(unsigned i=0;i<2;++i){
                LqCpuServiceTimeSample prepared{};CHECK(!service->sampleTime(i,prepared));
                CHECK(!prepared.bound && !prepared.session_cycles && prepared.generation==round-1);
                CHECK(prepared.own.now_ps==prepared.global.now_ps && prepared.own.phase==prepared.global.phase && prepared.own.denominator==prepared.global.denominator);
                if(!i){nativeOriginPs=prepared.global.now_ps;lastGlobal={prepared.global.now_ps,prepared.global.denominator,prepared.global.phase,prepared.global.period_num};}
            }
            for(unsigned i=0;i<2;++i) {
                const bool busy=peer && i==1;
                drivers[i]=std::make_unique<CheckedCpuScheduler>(scheduler,epoch,i,CheckedCpuScheduler::Board{
                    [](uint32_t,unsigned,uint64_t)->CheckedCpuScheduler::Read{throw std::runtime_error("unexpected idle MMIO read");},
                    [&,i,busy](uint32_t address,uint32_t value,unsigned size,uint64_t at){
                        CHECK(!busy && !cancel && !timerCancel && value==1 && size==4 && scheduler.nowNs()==at && !writes[i]);
                        CHECK(address==(systick?0x40000004u:0x40000008u));
                        CHECK(at>=origin+duration(systick?24:40) && at<=origin+duration(systick?55:48));
                        ++writes[i];trace+="irq"+std::to_string(i)+"@"+std::to_string(at-origin)+";";
                    }},
                    [&,i,busy](const CheckedCpuScheduler::Result& result){
                        try {
                            if(result.exception && !(expectedStall && i==0)){try{std::rethrow_exception(result.exception);}catch(const std::exception& error){std::cerr<<"IDLE_ERROR: "<<error.what()<<'\n';}}
                            std::cout<<"IDLE_CORE round="<<round<<" core="<<i<<" status="<<result.status<<" cycles="<<result.cycles<<" instructions="<<result.instructions<<" rejoins="<<result.rejoins<<" retries="<<result.nativeRetries<<'\n';
                            if(expectedStall && i==0){
                                CHECK(result.status==-ECANCELED && result.exception && !result.cycles && !result.instructions && !writes[i]);
                                try{std::rethrow_exception(result.exception);}catch(const std::exception& error){CHECK(std::string(error.what())=="checked CPU made no progress");}
                                std::cout<<"HOST_EXIT_STALL bounded=1 core=0 noGuestUnits=1\n";
                            }else CHECK(!result.status && !result.exception);
                            uint64_t r4=0,r5=0,r6=0;unsigned bits=0;
                            CHECK(!drivers[i]->session().getReg(4,r4,bits) && !drivers[i]->session().getReg(5,r5,bits) && !drivers[i]->session().getReg(6,r6,bits));
                            if(expectedStall && i==0){CHECK(!r4 && !r5 && !r6 && !result.cancelled);}
                            else if(cancel || timerCancel){CHECK(result.cancelled && !writes[i] && !r4 && !r5 && !r6 && result.instructions==(timerCancel?10:4) && result.cycles>result.instructions);}
                            else if(busy){CHECK(!result.cancelled && result.stop==LQ_STOP_BREAKPOINT && result.instructions==81 && result.cycles==81 && r6==1 && !writes[i]);}
                            else {CHECK(!result.cancelled && result.stop==LQ_STOP_BREAKPOINT && result.instructions==(systick?14:8) && result.cycles>result.instructions && r6==1 && writes[i]==1);CHECK(systick?r4==1 && !r5:r5==1 && !r4);}
                            cycles[i]=result.cycles;rejoins+=result.rejoins;complete([&]{return drivers[i]->close();});CHECK(leases[i*2].expired() && leases[i*2+1].expired());++sessions;
                            if(++stopped==2){
                                if(cancel)CHECK(cycles[1]>cycles[0]);
                                all+=std::to_string(round)+":"+trace+"|";
                                if(round<3)scheduler.scheduleAt(origin+duration(256),guard(begin));
                                else {complete([&]{return service->close();});CHECK(service->closed());finish();}
                            }
                        }catch(...){failure=std::current_exception();finish();}
                    },[&,i](uint64_t){
                        LqCpuServiceTimeSample observed{};CHECK(!service->sampleTime(i,observed));
                        const auto& value=observed.global;LqClock current{value.now_ps,value.denominator,value.phase,value.period_num};
                        CHECK(lq_clock_compare(&current,&lastGlobal)>=0 && value.now_ps>=nativeOriginPs);lastGlobal=current;
                        const auto ps=static_cast<uint64_t>(value.now_ps-nativeOriginPs);
                        const auto at=origin+ps/1000+(ps%1000!=0 || value.phase!=0);
                        CHECK(at<=scheduler.nowNs());++globalSamples;
                        if(drivers[i]->defersIdleIrq())++plannedSamples;
                    },planned);
                auto rom=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(4096);
                leases[i*2]=rom;leases[i*2+1]=ram;put32(*rom,0,0x20001000);put32(*rom,4,0x101);put32(*rom,15*4,0x201);put32(*rom,16*4,0x221);
                unsigned breakpoint=0;
                if(busy){for(unsigned n=0;n<80;++n)put16(*rom,0x100+2*n,0xbf00);put16(*rom,0x1a0,0x2601);breakpoint=0x1a2;}
                else if(systick || timerCancel){
                    const uint16_t setup[]={0x4807,0x2117,0x6041,0x2100,0x6081,0x2107,0x6001};
                    for(unsigned n=0;n<7;++n)put16(*rom,0x100+2*n,setup[n]);put32(*rom,0x120,0xe000e010);
                    unsigned at=0x10e;if(timerCancel){put16(*rom,at,0x2100);put16(*rom,at+2,0x6001);at+=4;}
                    put16(*rom,at,0xbf30);put16(*rom,at+2,0x3601);breakpoint=at+4;
                }else {put16(*rom,0x100,0x4807);put16(*rom,0x102,0x2101);put16(*rom,0x104,0x6001);put16(*rom,0x106,0xbf30);put16(*rom,0x108,0x3601);put32(*rom,0x120,0xe000e100);breakpoint=0x10a;}
                put16(*rom,breakpoint,0xe7fe);
                const uint16_t tickHandler[]={0x2100,0x6001,0x3401,0x601c,0x4770};for(unsigned n=0;n<5;++n)put16(*rom,0x200+2*n,tickHandler[n]);
                put16(*rom,0x220,0x3501);put16(*rom,0x222,0x603d);put16(*rom,0x224,0x4770);
                CHECK(!drivers[i]->start([&](CheckedCpuSession& cpu){
                    CHECK(!cpu.map(0,rom,5) && !cpu.map(0x20000000,ram,3) && !cpu.mapMmio(0x40000000,12,3));
                    CHECK(!cpu.reset(LQ_RESET_POWER) && !cpu.setReg(3,0x40000004) && !cpu.setReg(7,0x40000008) && !cpu.breakpoint(breakpoint,true));return 0;
                }));
                if(planned){
                    LqCpuServiceTimeSample before{},after{};CHECK(!service->sampleTime(i,before));
                    LqCpuIdleState idle{};const int queryStatus=drivers[i]->session().queryIdle(idle);
                    if(queryStatus){
                        for(unsigned j=0;j<=i;++j)complete([&]{return drivers[j]->abort();});
                        complete([&]{return service->close();});
                    }
                    CHECK(queryStatus==0);CHECK(!service->sampleTime(i,after));
                    CHECK(before.session_cycles==after.session_cycles && before.generation==after.generation &&
                        before.own.now_ps==after.own.now_ps && before.own.phase==after.own.phase &&
                        before.global.now_ps==after.global.now_ps && before.global.phase==after.global.phase);
                    ++plannedQueries;
                }
            }
            if(external)scheduler.scheduleAt(origin+duration(40),guard([&]{
                trace+="input@"+std::to_string(scheduler.nowNs()-origin)+";";
                for(unsigned i=0;i<(peer?1u:2u);++i)CHECK(!drivers[i]->session().setIrq(0,true) && !drivers[i]->session().setIrq(0,false));
            }));
            if(cancel || timerCancel){
                scheduler.scheduleAt(origin+duration(cancel?24:48),guard([&]{drivers[0]->requestStop();}));
                scheduler.scheduleAt(origin+duration(cancel?32:48),guard([&]{drivers[1]->requestStop();}));
            }
            scheduler.scheduleAt(origin+duration(128),guard([&]{CHECK(stopped==2);}));
        };
        scheduler.scheduleAt(1000,guard([&]{complete([&]{return service->start();});CHECK((service->supportedOperations()&(LQ_CPU_SERVICE_IDLE_OPS|LQ_CPU_SERVICE_TIMER_OPS))==(LQ_CPU_SERVICE_IDLE_OPS|LQ_CPU_SERVICE_TIMER_OPS));begin();}));scheduler.start();
        if(future.wait_for(std::chrono::seconds(25))!=std::future_status::ready){std::cerr<<"service idle timeout\n";std::_Exit(2);}
        scheduler.stop();if(failure)std::rethrow_exception(failure);CHECK(sessions==6 && round==3);
        CHECK(globalSamples>0);
        CHECK(planned ? plannedQueries==6 && (cancel || timerCancel || plannedSamples>0) : !plannedQueries && !plannedSamples);
        std::cout<<"PLANNED_IDLE enabled="<<planned<<" queries="<<plannedQueries<<" sleepingSamples="<<plannedSamples<<'\n';
        std::cout<<"SERVICE_IDLE cohorts=3 sessions=6 cyclesAccounted=1 mappingsReleased=1 terminalClosed=1 hz="<<config.reset_hz<<" rejoins="<<rejoins<<" globalSamples="<<globalSamples<<" globalMonotonic=1 coreHorizon=1 trace="<<all<<'\n';return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
