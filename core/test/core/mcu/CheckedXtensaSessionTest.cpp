// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include "lqemu/chip_cpu.h"
#include <chrono>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <thread>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
using namespace lasecsimul::mcu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
static void metadata(const CheckedFirmware& image){
    for(unsigned attempt=0;attempt<2;++attempt){
        auto module=LoadLibraryExW(image.library.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);CHECK(module);
        using Lookup=const LqCpuEngineChecked*(*)(const char*,uint32_t);auto lookup=reinterpret_cast<Lookup>(GetProcAddress(module,"lq_cpu_engine_checked"));CHECK(lookup);
        CHECK(!lookup(nullptr,2) && !lookup("tcg-arm",2) && !lookup("tcg-xtensa",1));auto api=lookup("tcg-xtensa",2);CHECK(api && api->exclusive_native_runtime && !api->cycles_per_instruction_exact);
        unsigned callbacks=0;LqCpuHost host{&callbacks,
            [](void* o,uint32_t,unsigned,uint64_t,LqMmioResult*)->uint32_t{++*static_cast<unsigned*>(o);return 0;},
            [](void* o,uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult*){++*static_cast<unsigned*>(o);}};
        LqCpuCreateInfo info{2,image.model.c_str(),image.descriptor.data(),image.descriptor.size()};
        LqCpu* value=reinterpret_cast<LqCpu*>(uintptr_t{0x1234});auto saved=value;auto bad=info;bad.descriptor_size=1;
        CHECK(api->create(&bad,&host,&value)<0 && value==saved);value=nullptr;
        CHECK(api->create(&info,&host,&value)==0 && value && api->close(&value)==0 && !value && !callbacks);
        CHECK(FreeLibrary(module) && !GetModuleHandleW(image.library.c_str()));
    }
}
static int test(int argc,wchar_t** argv){
    CHECK(argc==9);const uint32_t signature=std::stoul(argv[4]),zero=std::stoul(argv[5]),after=std::stoul(argv[6]);
    const uint64_t instructions=std::stoull(argv[7]);
    CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];
    auto image=loadCheckedFirmwareFile(options);CHECK(image.entryPoint);
    std::exception_ptr metadataError;
    std::thread metadataOwner([&]{try{metadata(image);}catch(...){metadataError=std::current_exception();}});
    metadataOwner.join();if(metadataError)std::rethrow_exception(metadataError);
    LqChipCpuConfig config{};CHECK(lq_chip_cpu_config(image.descriptor.data(),image.descriptor.size(),&config));
    lqemu::CheckedCpuSession* cpuOwner=nullptr;bool callbackReentryBlocked=false,foreignCloseBlocked=false;
    lqemu::CheckedCpuSession::Callbacks callbacks{
        [&](uint32_t address,unsigned size,uint64_t,LqMmioResult&)->uint32_t{
            CHECK(address==signature && size==4 && cpuOwner);
            uint64_t untouched=999;CHECK(cpuOwner->cycles(untouched)==-EBUSY && untouched==999);
            callbackReentryBlocked=true;
            int closeStatus=0;std::thread other([&]{closeStatus=cpuOwner->close();});other.join();
            CHECK(closeStatus==-EPERM);foreignCloseBlocked=true;return 0x11223344;
        },
        [&](uint32_t address,uint32_t value,unsigned size,uint64_t,LqMmioResult&){
            CHECK(address==signature && value==0x11223345 && size==4 && cpuOwner);
            uint64_t untouched=999;CHECK(cpuOwner->cycles(untouched)==-EBUSY && untouched==999);
            callbackReentryBlocked=true;
            int closeStatus=0;std::thread other([&]{closeStatus=cpuOwner->close();});other.join();
            CHECK(closeStatus==-EPERM);foreignCloseBlocked=true;
        }};
    lqemu::CheckedCpuSession session(image.library,image.model,image.descriptor,callbacks);CHECK(session.start()==0);
    cpuOwner=&session;
    std::vector<std::weak_ptr<void>> leases;
    for(auto& map:image.memory){
        if(signature>=map.base && uint64_t(signature)+4<=uint64_t(map.base)+map.size){
            const uint32_t before=signature-map.base,after=map.size-before-4;
            std::shared_ptr<void> owner=map.bytes?std::shared_ptr<void>(map.bytes):map.owner;
            void* host=map.bytes?static_cast<void*>(map.bytes->data()):map.host;CHECK(owner && host);
            leases.emplace_back(owner);
            if(before)CHECK(session.mapStorage(map.base,before,host,owner,map.access)==0);
            if(after)CHECK(session.mapStorage(signature+4,after,static_cast<uint8_t*>(host)+before+4,owner,map.access)==0);
            CHECK(session.mapMmio(signature,4,3)==0);continue;
        }
        if(map.bytes){leases.emplace_back(map.bytes);CHECK(session.map(map.base,map.bytes,map.access)==0);}
        else {leases.emplace_back(map.owner);CHECK(session.mapStorage(map.base,map.size,map.host,map.owner,map.access)==0);}
    }
    image.memory.clear();for(const auto& lease:leases)CHECK(!lease.expired());
    CHECK(session.reset(LQ_RESET_POWER)==0 && session.setReg(0,*image.entryPoint)==0);
    uint64_t pc=0;unsigned bits=0;CHECK(session.getReg(0,pc,bits)==0 && bits==32 && pc==*image.entryPoint);
    CHECK(session.breakpoint(*image.entryPoint,true)==0 && session.breakpoint(*image.entryPoint,true)==0);
    LqCpuCheckedRun run{};
    for(unsigned retry=0;;++retry){CHECK(retry<16 && session.run(64,run)==0 && run.has_stop && !run.time_status);if(run.result.stop!=LQ_STOP_EXIT)break;CHECK(!run.result.cycles);}
    CHECK(run.result.stop==LQ_STOP_BREAKPOINT && !run.result.cycles && run.result.pc==*image.entryPoint);
    CHECK(session.breakpoint(*image.entryPoint,false)==0);
    CHECK(session.watchpoint(signature,4,1,true)==0);
    for(unsigned retry=0;;++retry){CHECK(retry<16 && session.run(64,run)==0 && run.has_stop && !run.time_status);if(run.result.stop!=LQ_STOP_EXIT)break;CHECK(!run.result.cycles);}
    CHECK(run.result.stop==LQ_STOP_WATCHPOINT);
    CHECK(session.watchpoint(signature,4,1,false)==0);
    for(unsigned retry=0;;++retry){CHECK(retry<16 && session.run(64,run)==0 && run.has_stop && !run.time_status);if(run.result.stop!=LQ_STOP_EXIT)break;CHECK(!run.result.cycles);}
    CHECK(run.result.stop==LQ_STOP_SLEEP && run.result.pc==after);
    uint64_t cycles=0;CHECK(session.cycles(cycles)==0 && cycles==instructions);
    uint32_t value=0;CHECK(callbackReentryBlocked && foreignCloseBlocked);
    CHECK(session.debugAccess(zero,&value,4,false)==0 && value==42);
    LqCpuClockState clock{};CHECK(session.clock(clock)==0 && clock.frequency_hz==config.reset_hz);
    auto exact=[&](uint64_t n){CHECK(clock.now_ps==static_cast<int64_t>(n*clock.period_num/clock.denominator) && clock.phase==n*clock.period_num%clock.denominator);};exact(cycles);
    LqCpuIdleState query{};CHECK(session.queryIdle(query)==0 && query.sleeping);
    LqCpuIdleResult idle{};CHECK(session.idle(101,idle)==0 && idle.cycles==101 && !idle.wakeup);
    CHECK(session.cycles(cycles)==0 && cycles==instructions+101 && session.clock(clock)==0);exact(cycles);
    auto preserved=clock;CHECK(session.setFrequency(config.reset_hz/2,clock)==-ENOTSUP && !std::memcmp(&clock,&preserved,sizeof(clock)));
    std::exception_ptr foreignError;
    std::thread foreign([&]{try{uint64_t untouched=999;CHECK(session.cycles(untouched)==-EPERM && untouched==999);CHECK(session.requestExit());}catch(...){foreignError=std::current_exception();}});foreign.join();if(foreignError)std::rethrow_exception(foreignError);
    CHECK(session.queryIdle(query)==0 && !query.sleeping);
    CHECK(session.idle(1,idle)==-EAGAIN);
    CHECK(session.run(0,run)==0 && run.has_stop && run.result.stop==LQ_STOP_EXIT && !run.result.cycles && !run.time_status);
    size_t needed=999;uint8_t buffer[8];std::memset(buffer,0x5a,sizeof(buffer));CHECK(session.save(buffer,sizeof(buffer),needed)==-ENOTSUP && needed==999 && buffer[0]==0x5a);
    CHECK(session.load(buffer,sizeof(buffer))==-ENOTSUP);
    int status=-EAGAIN;for(unsigned retry=0;retry<1000 && (status==-EAGAIN || status==-EBUSY);++retry){status=session.close();if(status)std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    CHECK(status==0 && session.closed() && !session.requestExit());for(const auto& lease:leases)CHECK(lease.expired());
    lqemu::CheckedCpuSession second(image.library,image.model,image.descriptor,callbacks);CHECK(second.start()==-EBUSY && second.close()==0 && second.closed());
    std::cout<<"XTENSA CORE SESSION model="<<image.model<<" entry="<<*image.entryPoint<<" instructions="<<instructions
        <<" idle=101 break=1 watch=1 mmioReentry=blocked foreignClose=blocked clock=exact leases=retired restart=refused\n";return 0;
}
int wmain(int argc,wchar_t** argv){try{if(argc==9 && std::wstring(argv[8])==L"worker"){int status=1;std::exception_ptr error;std::thread owner([&]{try{status=test(argc,argv);}catch(...){error=std::current_exception();}});owner.join();if(error)std::rethrow_exception(error);return status;}return test(argc,argv);}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
