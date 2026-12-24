// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "mcu/lqemu/CheckedCpuService.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include <cerrno>
#include <chrono>
#include <cstring>
#include <iostream>
#include <limits>
#include <thread>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
using namespace lasecsimul::mcu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F> static void retry(F action){
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    for(;;){int status=action();if(!status)return;CHECK(status==-EAGAIN || status==-EBUSY);CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
}
static void metadata(const CheckedFirmware& image){
    for(unsigned n=0;n<2;++n){
        auto module=LoadLibraryExW(image.library.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);CHECK(module);
        using Lookup=const LqCpuServiceApi*(*)(const char*,uint32_t);
        auto lookup=reinterpret_cast<Lookup>(GetProcAddress(module,"lq_cpu_service_api"));CHECK(lookup);
        CHECK(!lookup(nullptr,1) && !lookup("tcg-arm",1) && !lookup("tcg-xtensa",2));
        auto api=lookup("tcg-xtensa",1);CHECK(api && api->max_cores==1 && !(api->flags&LQ_CPU_SERVICE_MULTIPLE_CORES));
        LqCpuCreateInfo core{2,image.model.c_str(),image.descriptor.data(),image.descriptor.size()};
        LqCpuServiceInfo info{1,1,&core};LqCpuService* handle=reinterpret_cast<LqCpuService*>(uintptr_t{0x1234});auto saved=handle;
        auto bad=info;bad.core_count=2;CHECK(api->create(&bad,&handle)==-EINVAL && handle==saved);
        CHECK(api->create(&info,&handle)==0 && handle && api->close(&handle)==0 && !handle);
        CHECK(FreeLibrary(module) && !GetModuleHandleW(image.library.c_str()));
    }
}
static int test(int argc,wchar_t** argv){
    CHECK(argc==9);const uint32_t signature=std::stoul(argv[4]),zero=std::stoul(argv[5]),after=std::stoul(argv[6]);
    const unsigned epochs=std::stoul(argv[7]);CHECK(epochs>0 && epochs<=10000);
    CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];
    auto profile=loadCheckedFirmwareFile(options);const uint64_t instructions=profile.model=="esp32s3-lx7"?16:15;
    std::exception_ptr metadataError;std::thread loader([&]{try{metadata(profile);}catch(...){metadataError=std::current_exception();}});loader.join();if(metadataError)std::rethrow_exception(metadataError);
    bool mixed=false;try{lqemu::CheckedCpuService invalid(profile.library,{{profile.model,profile.descriptor},{"cortex-m4f",profile.descriptor}});}catch(const std::invalid_argument&){mixed=true;}CHECK(mixed);
    auto service=std::make_shared<lqemu::CheckedCpuService>(profile.library,std::vector<lqemu::CheckedCpuService::Core>{{profile.model,profile.descriptor}});
    profile.descriptor.clear();retry([&]{return service->start();});CHECK(service->start()==-EALREADY && service->supportsClock());
    LqCpuServiceTimeSample previous{};CHECK(service->sampleTime(0,previous)==0 && !previous.bound && !previous.generation && !previous.session_cycles);
    CHECK(service->beginTime(previous)==0 && previous.own.now_ps==0 && previous.global.now_ps==0);
    uint64_t total=0;
    for(unsigned epoch=1;epoch<=epochs;++epoch){
        auto image=loadCheckedFirmwareFile(options);
        lqemu::CheckedCpuSession::Callbacks callbacks{
            [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("old/unmapped read callback");},
            [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){throw std::runtime_error("old/unmapped write callback");}};
        CHECK(service->beginTime(previous)==0 && !previous.bound && previous.generation==epoch-1);
        lqemu::CheckedCpuSession session(service,0,callbacks);CHECK(session.start()==0);
        CHECK(service->close()==-EBUSY && !service->closed());
        auto preserved=previous;CHECK(service->beginTime(previous)==-EBUSY && !std::memcmp(&previous,&preserved,sizeof(previous)));
        lqemu::CheckedCpuSession duplicate(service,0,callbacks);CHECK(duplicate.start()==-EBUSY && duplicate.close()==0);
        uint64_t reg=999;unsigned bits=0;CHECK(session.getReg(2,reg,bits)==0 && !reg && bits==32);
        LqCpuIdleState idleState{};CHECK(session.queryIdle(idleState)==0 && idleState.sleeping && idleState.deadline_ps==std::numeric_limits<int64_t>::max());
        std::vector<std::weak_ptr<void>> leases;
        for(auto& map:image.memory){
            if(map.bytes){leases.emplace_back(map.bytes);CHECK(session.map(map.base,map.bytes,map.access)==0);}
            else{leases.emplace_back(map.owner);CHECK(session.mapStorage(map.base,map.size,map.host,map.owner,map.access)==0);}
        }
        image.memory.clear();for(const auto& lease:leases)CHECK(!lease.expired());
        CHECK(session.reset(LQ_RESET_POWER)==0 && session.setReg(0,*image.entryPoint)==0);
        LqCpuCheckedRun result{};
        for(unsigned attempt=0;;++attempt){CHECK(attempt<32 && session.run(64,result)==0 && result.has_stop && !result.time_status);if(result.result.stop!=LQ_STOP_EXIT)break;CHECK(!result.result.cycles);}
        CHECK(result.result.stop==LQ_STOP_SLEEP && result.result.pc==after);
        uint64_t count=0;CHECK(session.cycles(count)==0 && count==instructions);
        uint32_t value=0;CHECK(session.debugAccess(signature,&value,4,false)==0 && value==0x11223345);CHECK(session.debugAccess(zero,&value,4,false)==0 && value==42);
        LqCpuIdleResult idle{};CHECK(session.idle(101,idle)==0 && idle.cycles==101 && !idle.wakeup);total+=instructions+101;
        LqCpuServiceTimeSample sample{};CHECK(service->sampleTime(0,sample)==0 && sample.bound && sample.generation==epoch && sample.session_cycles==instructions+101);
        CHECK(sample.own.now_ps==static_cast<int64_t>(total*sample.own.period_num/sample.own.denominator) && sample.own.phase==total*sample.own.period_num%sample.own.denominator);
        CHECK(sample.own.now_ps==sample.global.now_ps && sample.own.phase==sample.global.phase);
        auto sampled=sample;CHECK(service->sampleTime(0,sample)==0 && !std::memcmp(&sample,&sampled,sizeof(sample)));
        std::exception_ptr foreignError;std::thread foreign([&]{try{auto unchanged=sample;CHECK(service->sampleTime(0,sample)==-EPERM && !std::memcmp(&sample,&unchanged,sizeof(sample)));CHECK(session.requestExit());}catch(...){foreignError=std::current_exception();}});foreign.join();if(foreignError)std::rethrow_exception(foreignError);
        CHECK(session.breakpoint(*image.entryPoint,true)==0 && session.watchpoint(signature,4,1,true)==0);
        CHECK(session.setReg(2,0xdeadbeef)==0 && session.setIrq(0,true)==0);
        retry([&]{return session.close();});CHECK(session.closed() && !session.requestExit());
        for(const auto& lease:leases)CHECK(lease.expired());
        CHECK(service->sampleTime(0,previous)==0 && !previous.bound && !previous.session_cycles && previous.generation==epoch);
        CHECK(previous.own.now_ps==sampled.own.now_ps && previous.own.phase==sampled.own.phase);
    }
    retry([&]{return service->close();});CHECK(service->closed() && service->start()==-EBUSY);
    std::cout<<"XTENSA CORE SERVICE model="<<profile.model<<" epochs="<<epochs<<" clock=monotonic phase=preserved debug=cleared irq=cleared maps=retired boot=once\n";return 0;
}
int wmain(int argc,wchar_t** argv){try{if(argc==9 && std::wstring(argv[8])==L"worker"){int status=1;std::exception_ptr error;std::thread worker([&]{try{status=test(argc,argv);}catch(...){error=std::current_exception();}});worker.join();if(error)std::rethrow_exception(error);return status;}return test(argc,argv);}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
