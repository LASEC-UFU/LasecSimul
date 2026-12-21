// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuScheduler.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <thread>
using namespace lasecsimul::mcu;
using namespace lasecsimul::mcu::lqemu;
using namespace lasecsimul::simulation;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==6 || argc==7);const uint64_t origin=std::stoull(argv[5]);
        const char* clockMode=std::getenv("LASECSIMUL_LQEMU_CLOCK");const bool unsupported=argc==7 || !clockMode || std::string(clockMode)!="rational";
        CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];auto image=loadCheckedFirmwareFile(options);
        const std::weak_ptr<void> lease=image.memory.front().owner;
        Scheduler* self=nullptr;Scheduler scheduler(8,[&]{self->dirtySet().clear();return false;});self=&scheduler;
        scheduler.setRealTimeRate(std::stod(argv[4]));if(origin)scheduler.runUntil(origin);
        CheckedCpuScheduler* driver=nullptr;std::promise<void> done;auto future=done.get_future();std::exception_ptr failure;
        std::string trace;unsigned writes=0;
        CheckedCpuScheduler owner(scheduler,argv[1],image.model,image.descriptor,{
            [](uint32_t,unsigned,uint64_t)->CheckedCpuScheduler::Read{throw std::runtime_error("unexpected frequency fixture read");},
            [&](uint32_t address,uint32_t hz,unsigned size,uint64_t at){
                CHECK(address==0x40000000 && size==4 && at==scheduler.nowNs());++writes;
                const auto cycles=driver->result().cycles;const int status=driver->setFrequency(hz);
                CHECK(driver->result().cycles==cycles);
                if(unsupported){CHECK(writes==1 && status==-ENOTSUP);throw std::runtime_error("frequency capability unavailable");}
                CHECK(status==0);LqCpuClockState state{};CHECK(driver->session().clock(state)==0 && state.frequency_hz==hz);
                if(writes==1)CHECK(hz==168000000 && at==origin+188 && cycles==3);
                if(writes==2)CHECK(hz==8000000 && at==origin+206 && cycles==6 && state.phase);
                if(writes==3)CHECK(hz==16000000 && at==origin+581 && cycles==9 && state.phase);
                trace+=std::to_string(hz)+"@"+std::to_string(at)+",";
            }},[&](const CheckedCpuScheduler::Result& result){
                try{
                    if(unsupported){CHECK(result.status==-ECANCELED && result.exception && writes==1 && result.instructions==3 && result.cycles==3);}
                    else CHECK(!result.status && result.cancelled && writes==3 && result.instructions==10);
                }catch(...){failure=std::current_exception();}
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                for(;;){const int status=driver->close();if(!status)break;
                    if((status!=-EAGAIN && status!=-EBUSY) || std::chrono::steady_clock::now()>deadline){if(!failure)failure=std::make_exception_ptr(std::runtime_error("frequency driver close failed"));break;}
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));}
                if(!lease.expired())failure=std::make_exception_ptr(std::runtime_error("frequency backing retained"));
                scheduler.pause();done.set_value();
            },4096,CheckedCpuScheduler::Inputs::Continuous);
        driver=&owner;scheduler.pause();scheduler.start();
        scheduler.submitOwnerTask([&]{CHECK(driver->start([&](CheckedCpuSession& cpu){
            for(const auto& m:image.memory){const int s=cpu.mapStorage(m.base,m.size,m.host,m.owner,m.access);if(s)return s;}
            CHECK(cpu.mapMmio(0x40000000,4,3)==0);return cpu.reset(LQ_RESET_POWER);
        })==0);image.memory.clear();
            LqCpuClockState state{},before{};const int status=driver->session().clock(state);
            if(unsupported)CHECK(status==-ENOTSUP && driver->setFrequency(16000000)==-ENOTSUP);
            else{CHECK(status==0);before=state;CHECK(driver->setFrequency(0)==-EINVAL && driver->session().clock(state)==0 && state.now_ps==before.now_ps && state.phase==before.phase);}
        }).get();
        LqCpuClockState untouched{};CHECK(driver->session().clock(untouched)==-EPERM && driver->setFrequency(8000000)==-EPERM);
        if(!unsupported)scheduler.scheduleAt(origin+1000,[&]{CHECK(driver->requestStop());});
        scheduler.resume();if(future.wait_for(std::chrono::seconds(20))!=std::future_status::ready){std::cerr<<"frequency driver timeout\n";std::_Exit(2);}
        scheduler.stop();if(failure)std::rethrow_exception(failure);
        std::cout<<"Core frequency bridge: origin="<<origin<<" unsupported="<<unsupported<<" trace="<<trace<<" owner=1 counters=preserved leases=retired\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
