// Real Scheduler, shared native service and timestamped two-MCU board links.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuScheduler.hpp"
#include "lqemu/chip_cpu.h"
#include <array>
#include <cerrno>
#include <chrono>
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
int wmain(int argc,wchar_t** argv)
{
    try {
        CHECK(argc==5);std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);
        std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(file)),{});CHECK(!descriptor.empty());
        LqChipCpuConfig config{};CHECK(lq_chip_cpu_config(descriptor.data(),descriptor.size(),&config));
        // Retain the old CLI spelling; service idle is now supported, so the
        // former refusal case checks cancellation at the frontier after WFI.
        const std::wstring mode=argv[4];const bool cancel=mode==L"cancel",readThrow=mode==L"read-throw",commitThrow=mode==L"commit-throw",idleRefused=mode==L"idle-refused" || mode==L"idle-cancel" || mode==L"frontier-cancel";
        const bool epochRefused=mode==L"epoch-refused";
        CHECK(mode==L"normal" || cancel || readThrow || commitThrow || idleRefused || epochRefused);
        Scheduler *self=nullptr;Scheduler scheduler(8,[&]{self->dirtySet().clear();return false;});self=&scheduler;
        scheduler.setRealTimeRate(std::stod(argv[3]));
        auto service=std::make_shared<CheckedCpuService>(argv[1],std::vector<CheckedCpuService::Core>{{"cortex-m4f",descriptor},{"cortex-m4f",descriptor}});
        std::array<std::unique_ptr<CheckedCpuScheduler>,2> drivers;
        std::array<std::weak_ptr<std::vector<uint8_t>>,4> leases;
        std::array<unsigned,2> wire{},receipt{},ack{};unsigned stopped=0,round=0,total=0,busyRefused=0,lateRefused=0;
        uint64_t origin=0;std::string trace,allTrace;std::exception_ptr failure;std::promise<void> done;auto future=done.get_future();bool finished=false;
        auto finish=[&]{if(finished)return;finished=true;scheduler.pause();done.set_value();};
        auto guard=[&](auto action){return [&,action]{if(finished)return;try{action();}catch(...){failure=std::current_exception();finish();}};};
        std::function<void()> begin;
        begin=[&]{
            drivers={};wire={};receipt={};ack={};stopped=0;trace.clear();origin=scheduler.nowNs();++round;
            auto epoch=CheckedCpuScheduler::serviceEpoch(scheduler,service);
            std::array<LqCpuServiceTimeSample,2> initial{};CHECK(!service->sampleTime(0,initial[0]) && !service->sampleTime(1,initial[1]));
            const auto edge=[&](unsigned core,uint64_t cycle){
                const auto& sample=initial[core];
                auto own=sample.own;
                if(own.now_ps<sample.global.now_ps || (own.now_ps==sample.global.now_ps && own.phase<sample.global.phase))own=sample.global;
                const uint64_t phase=own.phase+cycle*own.period_num;
                const uint64_t ps=static_cast<uint64_t>(own.now_ps-initial[0].global.now_ps)+phase/own.denominator;
                return origin+ps/1000+(ps%1000!=0 || phase%own.denominator!=0);
            };
            const auto firstWrite=std::min(edge(0,3),edge(1,3)),externalAt=std::min(edge(0,4),edge(1,4));
            const auto idleStopNs=edge(0,6);
            for(unsigned i=0;i<2;++i) {
                const auto writeNs=edge(i,3),readNs=edge(i,4),ackNs=edge(i,5);
                drivers[i]=std::make_unique<CheckedCpuScheduler>(scheduler,epoch,i,CheckedCpuScheduler::Board{
                    [&,i,readNs](uint32_t address,unsigned size,uint64_t at){
                        CHECK(address==0x40000000 && size==4 && at==readNs && scheduler.nowNs()==at);
                        if(readThrow && !i)throw std::runtime_error("cohort sample failure");
                        CHECK(wire[1-i]==(i?99:18));
                        auto value=wire[1-i];return CheckedCpuScheduler::Read{value,[&,i,value,at]{receipt[i]=value;trace+="r"+std::to_string(i)+"="+std::to_string(value)+"@"+std::to_string(at-origin)+";";}};
                    },
                    [&,i,writeNs,ackNs](uint32_t address,uint32_t value,unsigned size,uint64_t at){
                        CHECK(size==4 && scheduler.nowNs()==at);
                        if(address==0x40000000){
                            CHECK(at==writeNs && value==(i?18:42));
                            if(commitThrow && !i)throw std::runtime_error("cohort commit failure");
                            wire[i]=value;trace+="w"+std::to_string(i)+"="+std::to_string(value)+"@"+std::to_string(at-origin)+";";
                        }else {CHECK(address==0x40000004 && at==ackNs && value==(i?99:18));ack[i]=value;trace+="a"+std::to_string(i)+"="+std::to_string(value)+"@"+std::to_string(at-origin)+";";}
                    }},
                    [&,i,writeNs,readNs,ackNs,idleStopNs](const CheckedCpuScheduler::Result& result){
                        try {
                            if(result.exception){try{std::rethrow_exception(result.exception);}catch(const std::exception& error){std::cerr<<"CPU_ERROR: "<<error.what()<<'\n';}}
                            if(result.status || result.cancelled)std::cout<<"CPU_RESULT core="<<i<<" status="<<result.status<<" cancelled="<<result.cancelled<<" cycles="<<result.cycles<<" instructions="<<result.instructions<<" stop="<<result.stop<<'\n';
                            if(!i && cancel)CHECK(result.cancelled && !result.status && result.cycles==3);
                            else if(!i && (readThrow || commitThrow))CHECK(result.status==-ECANCELED && result.exception && result.cycles==(readThrow?4:3));
                            else if(!i && idleRefused)CHECK(!result.status && result.cancelled && result.cycles==4 && result.instructions==4 && scheduler.nowNs()==idleStopNs);
                            else {
                                CHECK(!result.status && !result.cancelled && result.hasStop && result.stop==LQ_STOP_BREAKPOINT && result.cycles==5 && result.instructions==5);
                                CHECK(receipt[i]==(i?99:18) && ack[i]==receipt[i]);
                            }
                            if(!i && (readThrow || commitThrow)){
                                bool expected=false;try{std::rethrow_exception(result.exception);}catch(const std::runtime_error& error){expected=std::string(error.what())==(readThrow?"cohort sample failure":"cohort commit failure");}CHECK(expected);
                            }
                            complete([&]{return drivers[i]->close();});CHECK(leases[i*2].expired() && leases[i*2+1].expired());++total;
                            if(++stopped==2){
                                if(mode==L"normal"){
                                    const auto w=std::to_string(writeNs-origin),r=std::to_string(readNs-origin),a=std::to_string(ackNs-origin);
                                    CHECK(trace=="w0=42@"+w+";w1=18@"+w+";input@"+r+";nested@"+r+";r0=18@"+r+";r1=99@"+r+";a0=18@"+a+";a1=99@"+a+";");
                                }
                                allTrace+=std::to_string(round)+":"+trace+"|";
                                if(round<3)scheduler.scheduleAt(origin+10000,guard(begin));
                                else {complete([&]{return service->close();});CHECK(service->closed());finish();}
                            }
                        }catch(...){failure=std::current_exception();finish();}
                    });
                auto rom=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(4096);
                leases[i*2]=rom;leases[i*2+1]=ram;put32(*rom,0,0x20001000);put32(*rom,4,0x101);
                const uint8_t code[]={static_cast<uint8_t>(i?17:41),0x20,1,0x30,8,0x60,0x0a,0x68,0x1a,0x60,0xfe,0xe7};
                std::copy(std::begin(code),std::end(code),rom->begin()+0x100);
                if(idleRefused && !i){(*rom)[0x106]=0x30;(*rom)[0x107]=0xbf;}
                CHECK(!drivers[i]->start([&](CheckedCpuSession& cpu){
                    CHECK(!cpu.map(0,rom,5) && !cpu.map(0x20000000,ram,3) && !cpu.mapMmio(0x40000000,8,3));
                    CHECK(!cpu.reset(LQ_RESET_POWER) && !cpu.setReg(1,0x40000000) && !cpu.setReg(3,0x40000004) && !cpu.breakpoint(0x10a,true));return 0;
                }));
            }
            bool refused=false;try{CheckedCpuScheduler::serviceEpoch(scheduler,service);}catch(const std::runtime_error&){refused=true;}CHECK(refused);++busyRefused;
            scheduler.scheduleAt(origin+1,guard([&,epoch]{
                // The cohort now reserves driver slots at construction. A
                // duplicate late driver is refused before start() is reached.
                bool duplicate=false;
                try {CheckedCpuScheduler late(scheduler,epoch,0,{[](uint32_t,unsigned,uint64_t){return CheckedCpuScheduler::Read{};},[](uint32_t,uint32_t,unsigned,uint64_t){}},[](const auto&){});}
                catch(const std::invalid_argument& error){duplicate=std::string(error.what())=="service epoch core already has a driver";}
                CHECK(duplicate);++lateRefused;
            }));
            scheduler.scheduleAt(firstWrite-1,guard([&]{CHECK(!wire[0] && !wire[1] && !receipt[0] && !receipt[1]);}),LockstepSync::Quiet);
            scheduler.scheduleAt(externalAt,guard([&,externalAt]{
                trace+="input@"+std::to_string(externalAt-origin)+";";
                scheduler.scheduleAt(externalAt,guard([&,externalAt]{wire[0]=99;trace+="nested@"+std::to_string(externalAt-origin)+";";if(cancel)drivers[0]->requestStop();}));
            }));
            if(idleRefused)scheduler.scheduleAt(edge(0,6),guard([&]{
                uint64_t pc=0;unsigned bits=0;
                CHECK(!drivers[0]->session().getReg(15,pc,bits) && bits==32 && pc==0x108);
                CHECK(drivers[0]->result().cycles==4 && drivers[0]->result().instructions==4);
                CHECK(drivers[0]->requestStop());
            }));
        };
        scheduler.scheduleAt(1000,guard([&]{
            complete([&]{return service->start();});
            if(epochRefused){bool refused=false;try{CheckedCpuScheduler::serviceEpoch(scheduler,service);}catch(const std::runtime_error&){refused=true;}CHECK(refused);complete([&]{return service->close();});finish();}
            else begin();
        }));scheduler.start();
        if(future.wait_for(std::chrono::seconds(25))!=std::future_status::ready){std::cerr<<"cohort timeout\n";std::_Exit(2);}
        scheduler.stop();if(failure)std::rethrow_exception(failure);
        if(epochRefused){std::cout<<"SERVICE_EPOCH refused=1 terminalClosed=1\n";return 0;}
        CHECK(total==6 && busyRefused==3 && lateRefused==3);
        // Keep the old output field for existing collectors; it counts the
        // earlier constructor rejection of these late duplicate launches.
        std::cout<<"SERVICE_SCHEDULER cohorts=3 sessions=6 busyEpochRefused=3 lateStartRefused=3 mappingsReleased=1 terminalClosed=1 duplicateDriverRefused=3 hz="<<config.reset_hz<<" trace="<<allTrace<<'\n';return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
