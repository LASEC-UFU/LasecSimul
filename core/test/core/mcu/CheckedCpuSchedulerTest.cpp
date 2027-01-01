// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "simulation/Scheduler.hpp"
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
using lasecsimul::mcu::lqemu::CheckedCpuSession;
using lasecsimul::simulation::Scheduler;
#define CHECK(x) do {if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
static void put32(std::vector<uint8_t>& b,size_t p,uint32_t n)
{for(unsigned i=0;i<4;++i)b.at(p+i)=static_cast<uint8_t>(n>>(8*i));}

int wmain(int argc,wchar_t** argv)
{
    try {
        CHECK(argc==4 || argc==5);
        const bool throws=argc==5;
        std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);
        CHECK(file.good());std::vector<uint8_t> descriptor{std::istreambuf_iterator<char>(file),{}};
        std::promise<void> done;auto future=done.get_future();bool finished=false;
        std::exception_ptr failure;uint64_t instructions=0;bool checkpointReentryBlocked=false,apiReentryBlocked=false,foreignCloseBlocked=false;
        unsigned input=0,output=0,readReceipt=0;std::string trace;
        CheckedCpuSession* cpuOwner=nullptr;
        Scheduler* self=nullptr;
        Scheduler scheduler(8,[&]{self->dirtySet().clear();return false;});self=&scheduler;
        scheduler.setRealTimeRate(std::stod(argv[3]));
        CheckedCpuSession cpu(argv[1],"cortex-m4f",descriptor,{
            [&](uint32_t address,unsigned size,uint64_t cycle,LqMmioResult& result){
                CHECK(scheduler.isCurrentThreadWorker() && scheduler.nowNs()==450);
                CHECK(address==0x40000000 && size==4 && cycle==7 && input==99);
                LqCpuCheckpointConfig checkpointConfig{sizeof(LqCpuCheckpointConfig),LQ_CPU_CHECKPOINT_EXPERIMENTAL,1,4096,0,0};
                LqCpuCheckpointState checkpointState{};CHECK(cpuOwner && cpuOwner->beginCheckpoint(checkpointConfig,checkpointState)==-EBUSY);
                CHECK(cpuOwner->setIrq(0,true)==-EBUSY);
                CHECK(cpuOwner->close()==-EBUSY);checkpointReentryBlocked=true;apiReentryBlocked=true;
                // The owner-only active flag is non-atomic. A foreign caller
                // must be refused by ownership before the callback exclusion
                // gate reads that flag.
                int foreignClose=0;std::thread other([&]{foreignClose=cpuOwner->close();});other.join();
                CHECK(foreignClose==-EPERM);foreignCloseBlocked=true;
                result.exit=true;
                scheduler.scheduleAt(500,[&]{CHECK(input==99);readReceipt=99;trace+="read@500;";});
                return input;
            },
            [&](uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult& result){
                CHECK(scheduler.isCurrentThreadWorker() && scheduler.nowNs()==188);
                CHECK(address==0x40000000 && size==4 && cycle==6 && value==42);
                if(throws)throw std::runtime_error("intentional MMIO failure");
                result.exit=true;
                scheduler.scheduleAt(438,[&,value]{output=value;trace+="write@438;";});
            }});
        cpuOwner=&cpu;
        // Construction may happen on the UI thread; it must not initialize
        // native globals there, and it owns copies of caller metadata.
        std::fill(descriptor.begin(),descriptor.end(),0);
        uint64_t untouched=123;CHECK(cpu.cycles(untouched)==-EBUSY && untouched==123 && !cpu.requestExit());
        auto flash=std::make_shared<std::vector<uint8_t>>(4096);
        auto ram=std::make_shared<std::vector<uint8_t>>(128*1024);
        const std::weak_ptr<std::vector<uint8_t>> flashLease=flash,ramLease=ram;
        put32(*flash,0,0x2001f000);put32(*flash,4,0x101);put32(*flash,64,0x201);
        const uint8_t code[]={41,0x20,1,0x30,4,0x49,8,0x60,0x0a,0x68,0x30,0xbf,1,0x34,0xfe,0xe7};
        std::copy(std::begin(code),std::end(code),flash->begin()+0x100);
        (*flash)[0x200]=1;(*flash)[0x201]=0x35;(*flash)[0x202]=0x70;(*flash)[0x203]=0x47;
        put32(*flash,0x118,0x40000000);
        auto close=[&]{
            CHECK(scheduler.isCurrentThreadWorker());
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            for(;;){int s=cpu.close();if(!s)break;CHECK(s==-EBUSY || s==-EAGAIN);
                CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
            CHECK(cpu.closed() && !cpu.requestExit());
            CHECK(flashLease.expired() && ramLease.expired());
        };
        auto finish=[&]{scheduler.pause();finished=true;done.set_value();};
        auto at=[&](uint64_t ns,std::function<void()> action){
            scheduler.scheduleAt(ns,[&,action=std::move(action)]{
                if(finished)return;
                try {CHECK(scheduler.isCurrentThreadWorker());action();}
                catch(...){failure=std::current_exception();try{close();}catch(...){}finish();}
            });
        };
        auto run=[&](uint64_t budget,uint64_t count){
            uint64_t total=0;
            for(unsigned tries=0;tries<32;++tries){
                LqCpuCheckedRun answer{};CHECK(cpu.run(budget-total,answer)==0);
                CHECK(answer.has_stop && answer.time_status==0);
                total+=answer.result.instructions;instructions+=answer.result.instructions;CHECK(total<=count);
                if(total==count)return answer.result.stop;
                CHECK(answer.result.stop==LQ_STOP_EXIT);
            }
            throw std::runtime_error("CPU failed to make bounded progress");
        };
        at(0,[&]{
            // UI stop requests may race with loading/create/bootstrap. Publish
            // the native handle under the same mutex used by requestExit.
            std::promise<void> requesting;auto requested=requesting.get_future();
            std::jthread stopper([&](std::stop_token stop){
                cpu.requestExit();requesting.set_value();
                while(!stop.stop_requested()){cpu.requestExit();std::this_thread::yield();}
            });
            requested.wait();const int started=cpu.start();stopper.request_stop();stopper.join();
            if(started)throw std::runtime_error("checked CPU start failed: "+std::to_string(started));
            CHECK(cpu.map(0,flash,5)==0 && cpu.map(0x20000000,ram,7)==0 && cpu.mapMmio(0x40000000,4,3)==0);
            flash.reset();ram.reset();CHECK(!flashLease.expired() && !ramLease.expired());
            CHECK(cpu.reset(LQ_RESET_POWER)==0);
            std::exception_ptr foreignFailure;
            std::thread other([&]{try{uint64_t v=123;unsigned bits=777;
                CHECK(cpu.getReg(0,v,bits)==-EPERM && v==123 && bits==777);CHECK(cpu.requestExit());}
                catch(...){foreignFailure=std::current_exception();}});other.join();
            if(foreignFailure)std::rethrow_exception(foreignFailure);
            CHECK(run(0,0)==LQ_STOP_EXIT);
            std::vector<uint8_t> enable{1,0x48,2,0x49,8,0x60,0xfe,0xe7,1,0,0,0,0,0xe1,0,0xe0};
            CHECK(cpu.debugAccess(0x600,enable.data(),enable.size(),true)==0 && cpu.setReg(15,0x601)==0);
            CHECK(run(3,3)==LQ_STOP_BUDGET && cpu.setReg(15,0x101)==0);
        });
        // These fixture grants deliberately stop before the next input deadline.
        // The host adapter does not yet calculate grants for arbitrary circuits.
        at(188,[&]{CHECK(run(4,4)==LQ_STOP_EXIT);
            if(throws){auto error=cpu.takeCallbackFailure();CHECK(error);bool matched=false;
                try{std::rethrow_exception(error);}catch(const std::runtime_error& e){matched=std::string(e.what())=="intentional MMIO failure";}
                CHECK(matched && !cpu.takeCallbackFailure());close();finish();}});
        at(438,[&]{CHECK(output==0);}); // queued before the actual MMIO commit
        at(450,[&]{CHECK(output==42);input=99;trace+="input@450;";});
        at(450,[&]{CHECK(run(1,1)==LQ_STOP_EXIT);});
        at(501,[&]{CHECK(readReceipt==99 && run(1,1)==LQ_STOP_SLEEP);});
        at(563,[&]{LqCpuIdleResult answer{};CHECK(cpu.idle(3,answer)==0 && answer.cycles==3 && !answer.wakeup);});
        at(750,[&]{CHECK(cpu.setIrq(0,true)==0 && cpu.setIrq(0,false)==0);trace+="irq@750;";});
        at(750,[&]{CHECK(run(3,3)==LQ_STOP_BUDGET);});
        at(938,[&]{
            uint64_t r4=0,r5=0,cycles=0;unsigned bits=0;
            CHECK(cpu.getReg(4,r4,bits)==0 && r4==1 && bits==32);
            CHECK(cpu.getReg(5,r5,bits)==0 && r5==1 && cpu.cycles(cycles)==0 && cycles==15 && instructions==12);
            CHECK(trace=="write@438;input@450;read@500;irq@750;");
            CHECK(!cpu.takeCallbackFailure());close();finish();
        });
        scheduler.start();
        if(future.wait_for(std::chrono::seconds(20))!=std::future_status::ready){
            // A blocked native worker cannot safely be detached or have its storage freed.
            std::cerr<<"Core worker timeout\n";std::_Exit(2);
        }
        scheduler.stop();if(failure)std::rethrow_exception(failure);
        std::cout<<"Core checked CPU: worker=1 closed=1 leases=retired foreign=checked checkpointReentryBlocked="<<checkpointReentryBlocked<<" apiReentryBlocked="<<apiReentryBlocked<<" foreignCloseBlocked="<<foreignCloseBlocked<<" instructions="<<instructions
                 <<" callbackFailure="<<throws<<" trace="<<trace<<'\n';
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
