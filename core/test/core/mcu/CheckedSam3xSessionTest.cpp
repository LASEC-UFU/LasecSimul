// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/CheckedFirmwareLoader.hpp"
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "mcu/lqemu/CheckedCpuService.hpp"
#include "lqemu/chip_cpu.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace lasecsimul::mcu;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F> static void complete(F action){
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    for(;;){const int s=action();if(!s)return;CHECK(s==-EAGAIN || s==-EBUSY);CHECK(std::chrono::steady_clock::now()<end);std::this_thread::yield();}
}
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==6);const bool serviceMode=std::wstring(argv[4])==L"service";
    CHECK(serviceMode || std::wstring(argv[4])==L"exclusive");
    auto work=[&]{
        const auto descriptor=readCheckedChipDescriptorFile(argv[2]);LqChipCpuConfig config{};
        CHECK(lq_chip_cpu_config(descriptor.data(),descriptor.size(),&config) && std::string(config.model)=="cortex-m3");
        LqChipView view{};CHECK(lq_chip_open(&view,descriptor.data(),descriptor.size()));
        const size_t cpuAt=lq_chip_record(&view,LQ_CHIP_CPU,0)-descriptor.data();
        for(unsigned control=0;control<4;++control){
            auto invalid=descriptor;
            auto put=[&](unsigned index,uint32_t value){for(unsigned n=0;n<4;++n)invalid[cpuAt+index*4+n]=static_cast<uint8_t>(value>>(n*8));};
            if(control==0)put(1,lq_chip_word(lq_chip_record(&view,LQ_CHIP_CPU,0),0));
            if(control==1)put(4,0);
            if(control==2)put(4,9);
            if(control==3)put(3,497);
            CheckedCpuSession rejected(argv[1],"cortex-m3",invalid,{
                [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("rejected read");},
                [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){throw std::runtime_error("rejected write");}});
            CHECK(rejected.start()<0 && rejected.closed());
            CHECK(rejected.close()==0);
        }
        std::shared_ptr<CheckedCpuService> service;
        if(serviceMode){service=std::make_shared<CheckedCpuService>(argv[1],std::vector<CheckedCpuService::Core>{{"cortex-m3",descriptor}});complete([&]{return service->start();});}
        const unsigned epochs=serviceMode?3:1;uint64_t previousGeneration=0;
        for(unsigned epoch=0;epoch<epochs;++epoch){
            CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];
            auto image=loadCheckedFirmwareFile(options);CHECK(image.model=="cortex-m3" && image.memory.size()==4 && !image.entryPoint);
            const void *flash=nullptr,*boot=nullptr;
            for(const auto& map:image.memory){if(map.base==0x80000)flash=map.host;if(map.base==0)boot=map.host;}
            CHECK(flash && flash==boot);
            uint8_t* ram=nullptr;std::vector<std::weak_ptr<void>> leases;
            for(const auto& map:image.memory){if(map.base==0x20070000)ram=static_cast<uint8_t*>(map.host);leases.push_back(map.owner);}
            CHECK(ram);auto word=[&](unsigned n){uint32_t out;std::memcpy(&out,ram+n*4,4);return out;};
            unsigned writes=0,frontiers=0,stalls=0;uint64_t cycles=0,instructions=0;
            bool callbackReentryBlocked=false,foreignCloseBlocked=false;CheckedCpuSession* cpuOwner=nullptr;
            CheckedCpuSession::Callbacks callbacks{
                [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected read");},
                [&](uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult& out){
                    CHECK(address==0x50000000 && size==4 && cycle>=cycles && value==(writes?15u:60u));
                    uint64_t untouched=77;CHECK(cpuOwner && cpuOwner->cycles(untouched)==-EBUSY && untouched==77);
                    callbackReentryBlocked=true;
                    int closeStatus=0;std::thread other([&]{closeStatus=cpuOwner->close();});other.join();
                    CHECK(closeStatus==-EPERM);foreignCloseBlocked=true;
                    ++writes;out.exit=true;
                }};
            auto cpu=serviceMode?std::make_unique<CheckedCpuSession>(service,0,callbacks):std::make_unique<CheckedCpuSession>(argv[1],"cortex-m3",descriptor,callbacks);
            cpuOwner=cpu.get();
            const int started=cpu->start();if(started)throw std::runtime_error("Cortex-M3 start refused: "+std::to_string(started));
            for(const auto& map:image.memory)CHECK(cpu->mapStorage(map.base,map.size,map.host,map.owner,map.access)==0);
            CHECK(cpu->mapMmio(0x50000000,4,3)==0 && cpu->reset(LQ_RESET_POWER)==0);
            LqCpuClockState initial{};CHECK(cpu->clock(initial)==0 && initial.frequency_hz==config.reset_hz);
            CHECK(cpu->setIrq(45,true)==-EINVAL && cpu->setIrq(44,false)==0);
            size_t needed=123;uint8_t sentinel[16];std::memset(sentinel,0xa5,sizeof(sentinel));
            CHECK(cpu->save(sentinel,sizeof(sentinel),needed)==-ENOTSUP && needed==123);
            CHECK(cpu->load(sentinel,sizeof(sentinel))==-ENOTSUP);
            CHECK(std::all_of(std::begin(sentinel),std::end(sentinel),[](uint8_t n){return n==0xa5;}));
            uint64_t foreignValue=123;unsigned foreignBits=777;int foreignStatus=0;
            std::thread other([&]{foreignStatus=cpu->getReg(0,foreignValue,foreignBits);});other.join();
            CHECK(foreignStatus==-EPERM && foreignValue==123 && foreignBits==777);
            CHECK(cpu->breakpoint(0x80300,true)==0);
            auto step=[&]{
                LqCpuCheckedRun run{};const int status=cpu->run(1,run);
                if(auto error=cpu->takeCallbackFailure())std::rethrow_exception(error);
                if(serviceMode && status==LQ_CPU_RUN_SERVICE && run.native_service==LQ_CPU_SERVICE_FRONTIER){
                    CHECK(!run.has_stop && !run.result.cycles && !run.result.instructions && !run.time_status);
                    ++frontiers;CHECK(++stalls<=16);return LQ_STOP_EXIT;
                }
                if(status || !run.has_stop || run.time_status)throw std::runtime_error("M3 run status="+std::to_string(status)+" service="+std::to_string(run.native_service)+" time="+std::to_string(run.time_status)+" cyclesBefore="+std::to_string(cycles)+" writes="+std::to_string(writes));
                CHECK(status==0 && run.has_stop && !run.time_status && run.result.cycles<=1 && run.result.instructions<=run.result.cycles);
                if(run.result.cycles)stalls=0;else CHECK(++stalls<=16);
                cycles+=run.result.cycles;instructions+=run.result.instructions;return run.result.stop;
            };
            LqStop stop=LQ_STOP_EXIT;
            for(unsigned n=0;n<512 && stop!=LQ_STOP_SLEEP;++n)stop=step();
            CHECK(stop==LQ_STOP_SLEEP && !writes);
            CHECK(((word(0)>>4)&0xfff)==0xc23 && (word(1)&0x00f00000)==0 && word(2)==0xa0);
            CHECK(cpu->setIrq(44,true)==0);
            for(unsigned n=0;n<512 && !writes;++n)step();
            CHECK(writes==1 && word(12/4)==60 && word(16/4)==1);
            CHECK(cpu->setIrq(44,false)==0);
            stop=LQ_STOP_EXIT;
            for(unsigned n=0;n<512 && stop!=LQ_STOP_SLEEP;++n)stop=step();
            CHECK(stop==LQ_STOP_SLEEP && writes==1);
            LqCpuIdleState query{};CHECK(cpu->queryIdle(query)==0 && query.sleeping);
            LqCpuIdleResult idle{};CHECK(cpu->idle(200,idle)==0 && idle.wakeup && idle.cycles>0 && idle.cycles<=200);
            cycles+=idle.cycles;
            stop=LQ_STOP_EXIT;
            for(unsigned n=0;n<512 && stop!=LQ_STOP_BREAKPOINT;++n)stop=step();
            CHECK(stop==LQ_STOP_BREAKPOINT && writes==2 && word(20/4)==15);
            uint64_t nativeCycles=0;CHECK(cpu->cycles(nativeCycles)==0 && nativeCycles==cycles);
            LqCpuClockState clock{};CHECK(cpu->clock(clock)==0 && clock.frequency_hz==config.reset_hz);
            CHECK(clock.denominator==initial.denominator && clock.period_num==initial.period_num);
            const uint64_t ticks=initial.phase+cycles*initial.period_num;
            CHECK(clock.phase==ticks%clock.denominator && clock.now_ps==initial.now_ps+static_cast<int64_t>(ticks/clock.denominator));
            if(serviceMode){LqCpuServiceTimeSample sample{};CHECK(service->sampleTime(0,sample)==0 && sample.bound && sample.generation>previousGeneration && sample.session_cycles==cycles);previousGeneration=sample.generation;}
            image.memory.clear();CHECK(!leases.front().expired());
            complete([&]{return cpu->close();});for(const auto& lease:leases)CHECK(lease.expired());
            CHECK(callbackReentryBlocked && foreignCloseBlocked);
            std::cout<<"SAM3X SESSION epoch="<<epoch<<" mode="<<(serviceMode?"service":"exclusive")<<" hz="<<config.reset_hz<<" cpuidPart=c23 fpu=absent priorityBits=4 irq=44 ipsr=60 systick=15 cycles="<<cycles<<" instructions="<<instructions<<" frontiers="<<frontiers<<" callbackReentryBlocked="<<callbackReentryBlocked<<" foreignCloseBlocked="<<foreignCloseBlocked<<" maps=retired\n";
        }
        if(service){complete([&]{return service->close();});CHECK(service->closed());}
    };
    if(std::wstring(argv[5])==L"worker"){std::exception_ptr error;std::thread worker([&]{try{work();}catch(...){error=std::current_exception();}});worker.join();if(error)std::rethrow_exception(error);}
    else{CHECK(std::wstring(argv[5])==L"main");work();}
    std::cout<<"SAM3X CORE SESSION passed=1 profileRefusals=4 terminalClosed=1\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
