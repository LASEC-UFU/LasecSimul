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
#include <stdexcept>
#include <thread>
using namespace lasecsimul::mcu::lqemu;
using namespace lasecsimul::simulation;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
static void put32(std::vector<uint8_t>& b,size_t p,uint32_t n)
{for(unsigned i=0;i<4;++i)b.at(p+i)=static_cast<uint8_t>(n>>(8*i));}
int wmain(int argc,wchar_t** argv)
{
    try{
        CHECK(argc==5);
        std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);CHECK(file.good());
        std::vector<uint8_t> descriptor{std::istreambuf_iterator<char>(file),{}};
        LqChipCpuConfig config{};CHECK(lq_chip_cpu_config(descriptor.data(),descriptor.size(),&config));
        const std::wstring mode=argv[4];
        const bool readThrow=mode==L"read-throw",writeThrow=mode==L"write-throw",commitThrow=mode==L"commit-throw",cancel=mode==L"cancel";
        CHECK(mode==L"normal" || mode==L"boundary" || mode==L"small" || readThrow || writeThrow || commitThrow || cancel);
        const auto edge=[&](uint64_t cycles){return (cycles*1000000000+config.reset_hz-1)/config.reset_hz;};
        const uint64_t writeNs=edge(7),readNs=edge(8),irqNs=edge(12),endNs=edge(15);
        const uint64_t inputNs=mode==L"boundary"?readNs:writeNs+(readNs-writeNs)/5;
        if(mode==L"boundary")CHECK((8ULL*1000000000)%config.reset_hz==0);
        CHECK(writeNs<inputNs && inputNs<=readNs);
        Scheduler* self=nullptr;Scheduler scheduler(8,[&]{self->dirtySet().clear();return false;});self=&scheduler;
        scheduler.setRealTimeRate(std::stod(argv[3]));
        std::promise<void> done;auto future=done.get_future();std::exception_ptr failure;
        std::string trace;unsigned output=0,input=0,receipt=0;bool sawOld=false,sawNested=false;
        auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
        std::weak_ptr<std::vector<uint8_t>> flashLease=flash,ramLease=ram;
        put32(*flash,0,0x2001f000);put32(*flash,4,0x601);put32(*flash,64,0x201);
        // Enable IRQ0 in three real instructions, then fall into the program.
        const uint8_t code[]={9,0x48,10,0x49,8,0x60,41,0x20,1,0x30,5,0x49,8,0x60,0x0a,0x68,0x30,0xbf,1,0x34,0xfe,0xe7};
        std::copy(std::begin(code),std::end(code),flash->begin()+0x600);
        put32(*flash,0x620,0x40000000);put32(*flash,0x628,1);put32(*flash,0x62c,0xe000e100);
        (*flash)[0x200]=1;(*flash)[0x201]=0x35;(*flash)[0x202]=0x70;(*flash)[0x203]=0x47;
        CheckedCpuScheduler* owner=nullptr;
        CheckedCpuScheduler driver(scheduler,argv[1],"cortex-m4f",descriptor,{
            [&](uint32_t address,unsigned size,uint64_t at){
                CHECK(scheduler.isCurrentThreadWorker() && address==0x40000000 && size==4 && at==readNs && input==99);
                if(readThrow)throw std::runtime_error("sample failure");
                const auto value=input;
                return CheckedCpuScheduler::Read{value,[&,value,at]{
                    CHECK(scheduler.nowNs()==at && value==99);
                    if(commitThrow)throw std::runtime_error("read commit failure");
                    receipt=value;trace+="read@"+std::to_string(at)+";";
                }};
            },
            [&](uint32_t address,uint32_t value,unsigned size,uint64_t at){
                CHECK(scheduler.isCurrentThreadWorker() && scheduler.nowNs()==writeNs && at==writeNs && sawOld);
                CHECK(address==0x40000000 && size==4 && value==42);
                if(writeThrow)throw std::runtime_error("write commit failure");
                output=value;trace+="write@"+std::to_string(at)+";";
                // A device output dynamically creates a deadline earlier than
                // the IRQ that bounded the CPU's original grant.
                scheduler.scheduleAt(inputNs,[&]{input=99;trace+="input@"+std::to_string(inputNs)+";";
                    if(cancel)CHECK(owner->requestStop());});
            }},
            [&](const CheckedCpuScheduler::Result& result){
                try{
                    CHECK(scheduler.isCurrentThreadWorker() && sawOld);
                    const bool error=readThrow || writeThrow || commitThrow;
                    CHECK((result.status==-ECANCELED)==error && result.cancelled==cancel);
                    if(error){CHECK(result.exception);bool expected=false;
                        try{std::rethrow_exception(result.exception);}catch(const std::runtime_error& e){
                            expected=std::string(e.what())==(readThrow?"sample failure":writeThrow?"write commit failure":"read commit failure");}
                        CHECK(expected && result.instructions==(writeThrow?7:8));
                    }else if(cancel){CHECK(result.status==0 && result.instructions==7 && result.cycles==7);}
                    else{
                        CHECK(result.status==0 && result.hasStop && result.stop==LQ_STOP_BREAKPOINT && result.instructions==12 && result.cycles==15);
                        CHECK(scheduler.nowNs()==endNs && sawNested && output==42 && receipt==99);
                        CHECK(trace=="write@"+std::to_string(writeNs)+";input@"+std::to_string(inputNs)+";read@"+std::to_string(readNs)+";irq@"+std::to_string(irqNs)+";");
                        uint64_t r4=0,r5=0;unsigned bits=0;
                        CHECK(owner->session().getReg(4,r4,bits)==0 && r4==1 && owner->session().getReg(5,r5,bits)==0 && r5==1);
                    }
                }catch(...){failure=std::current_exception();}
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                for(;;){int s=owner->close();if(!s)break;
                    if((s!=-EAGAIN && s!=-EBUSY) || std::chrono::steady_clock::now()>deadline){
                        if(!failure)failure=std::make_exception_ptr(std::runtime_error("driver close failed"));break;}
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));}
                if(!flashLease.expired() || !ramLease.expired())failure=std::make_exception_ptr(std::runtime_error("driver backing retained after close"));
                scheduler.pause();done.set_value();
            },mode==L"small"?1:4096);
        owner=&driver;
        // Pure observation cannot reach CPU inputs and must see no early MMIO.
        scheduler.scheduleAt(writeNs-1,[&]{if(output!=0)failure=std::make_exception_ptr(std::runtime_error("early write"));sawOld=true;},LockstepSync::Quiet);
        scheduler.scheduleAt(irqNs,[&]{
            scheduler.scheduleAt(irqNs,[&]{
                sawNested=true;int a=owner->session().setIrq(0,true),b=owner->session().setIrq(0,false);
                if(a || b)failure=std::make_exception_ptr(std::runtime_error("IRQ rejected"));
                trace+="irq@"+std::to_string(irqNs)+";";
            });
        });
        scheduler.scheduleAt(0,[&]{
            try{CHECK(driver.start([&](CheckedCpuSession& cpu){
                CHECK(cpu.map(0,flash,5)==0 && cpu.map(0x20000000,ram,7)==0 && cpu.mapMmio(0x40000000,4,3)==0);
                flash.reset();ram.reset();CHECK(cpu.reset(LQ_RESET_POWER)==0 && cpu.breakpoint(0x614,true)==0);return 0;
            })==0);}catch(...){failure=std::current_exception();scheduler.pause();done.set_value();}
        });
        scheduler.start();
        if(future.wait_for(std::chrono::seconds(20))!=std::future_status::ready){std::cerr<<"driver timeout\n";std::_Exit(2);}
        scheduler.stop();if(failure)std::rethrow_exception(failure);
        std::cout<<"Core automatic grants: cycles="<<driver.result().cycles<<" instructions="<<driver.result().instructions
                 <<" closed=1 hz="<<config.reset_hz<<" trace="<<trace<<'\n';
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
