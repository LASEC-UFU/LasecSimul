// Real Core host + optional native service integration.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuService.hpp"
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do {if(!(x))throw std::runtime_error(std::string("check failed: ")+ #x);}while(0)
template<class F> static void complete(F operation)
{
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    for(;;){const int s=operation();if(!s)return;CHECK(s==-EAGAIN);CHECK(std::chrono::steady_clock::now()<end);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
}
static void put32(std::vector<uint8_t>& data,unsigned at,uint32_t value)
{for(unsigned i=0;i<4;++i)data[at+i]=static_cast<uint8_t>(value>>(8*i));}
static void expectAdvance(const LqCpuServiceTimeSample& before,const LqCpuServiceTimeSample& after)
{
    CHECK(before.own.denominator==before.global.denominator && before.own.period_num==before.global.period_num);
    auto expected=before.own;
    if(expected.now_ps<before.global.now_ps || (expected.now_ps==before.global.now_ps && expected.phase<before.global.phase))expected=before.global;
    CHECK(expected.period_num<=UINT64_MAX/4 && expected.phase<=UINT64_MAX-4*expected.period_num);
    const auto ticks=expected.phase+4*expected.period_num;
    expected.now_ps+=static_cast<int64_t>(ticks/expected.denominator);expected.phase=ticks%expected.denominator;
    CHECK(after.own.now_ps==expected.now_ps && after.own.phase==expected.phase && after.own.period_num==expected.period_num && after.own.denominator==expected.denominator);
}
struct Binding {
    std::unique_ptr<CheckedCpuSession> cpu;
    std::weak_ptr<std::vector<uint8_t>> flash;
    std::shared_ptr<std::vector<uint8_t>> ram;
    std::shared_ptr<unsigned> writes;
};
static Binding binding(std::shared_ptr<CheckedCpuService> service,unsigned slot,unsigned initial,bool throws,bool broken=false)
{
    auto writes=std::make_shared<unsigned>(0);
    CheckedCpuSession::Callbacks callbacks{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected read");},
        [writes,initial,throws](uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult&){
            CHECK(address==0x40000000 && value==initial+1 && size==4 && cycle==3);++*writes;
            if(throws)throw std::runtime_error("service callback failure");
        }};
    auto cpu=std::make_unique<CheckedCpuSession>(service,slot,std::move(callbacks));CHECK(cpu->start()==0);
    auto flash=std::make_shared<std::vector<uint8_t>>(4096);auto ram=std::make_shared<std::vector<uint8_t>>(4096);
    put32(*flash,0,0x20001000);put32(*flash,4,9);
    (*flash)[8]=static_cast<uint8_t>(initial);(*flash)[9]=0x20;(*flash)[10]=broken?2:1;(*flash)[11]=0x30;
    (*flash)[12]=8;(*flash)[13]=0x60;(*flash)[14]=0x10;(*flash)[15]=0x60;(*flash)[16]=0xfe;(*flash)[17]=0xe7;
    CHECK(cpu->map(0,flash,5)==0 && cpu->map(0x20000000,ram,3)==0 && cpu->mapMmio(0x40000000,4,3)==0);
    CHECK(cpu->reset(LQ_RESET_POWER)==0 && cpu->setReg(1,0x20000000)==0 && cpu->setReg(2,0x40000000)==0);
    return {std::move(cpu),flash,ram,writes};
}
static bool step(CheckedCpuSession& cpu)
{
    for(unsigned i=0;i<16;++i) {
        LqCpuCheckedRun run{};int status=cpu.run(1,run);
        if(status==LQ_CPU_RUN_SERVICE && run.native_service==LQ_CPU_SERVICE_FRONTIER) {
            CHECK(!run.has_stop && !run.result.cycles && !run.result.instructions);return false;
        }
        CHECK(status==0 && run.has_stop && !run.time_status);
        if(!run.result.cycles){CHECK(!run.result.instructions);continue;}
        CHECK(run.result.cycles==1 && run.result.instructions==1);return true;
    }
    throw std::runtime_error("no native progress");
}
int wmain(int argc,wchar_t** argv)
{
    try {
        CHECK(argc>=3 && argc<=5);std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);
        std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(file)),{});CHECK(!descriptor.empty());
        const bool frontier=argc>3 && std::wstring(argv[3])==L"frontier";
        const bool throws=argc>3 && std::wstring(argv[3])==L"throw";
        const bool broken=argc>3 && std::wstring(argv[3])==L"broken";
        unsigned rounds=64;
        if(argc==5){size_t end=0;const auto parsed=std::stoul(argv[4],&end);CHECK(end==std::wstring(argv[4]).size() && parsed>=64 && parsed<=4096);rounds=static_cast<unsigned>(parsed);}
        const auto started=std::chrono::steady_clock::now();
        auto resourceSample=[&](unsigned round){
#ifdef _WIN32
            using ReadMemory=BOOL(WINAPI*)(HANDLE,PPROCESS_MEMORY_COUNTERS,DWORD);
            const auto read=reinterpret_cast<ReadMemory>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"K32GetProcessMemoryInfo"));
            PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof(memory);DWORD handles=0;
            FILETIME created{},ended{},kernel{},user{};
            CHECK(read && read(GetCurrentProcess(),reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&memory),sizeof(memory)));
            CHECK(GetProcessHandleCount(GetCurrentProcess(),&handles) && GetProcessTimes(GetCurrentProcess(),&created,&ended,&kernel,&user));
            const auto ticks=[](FILETIME value){return (uint64_t(value.dwHighDateTime)<<32)|value.dwLowDateTime;};
            const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count();
            std::cout<<"SERVICE_RESOURCE_SAMPLE={\"round\":"<<round<<",\"workingSetBytes\":"<<memory.WorkingSetSize
                     <<",\"privateBytes\":"<<memory.PrivateUsage<<",\"handles\":"<<handles
                     <<",\"cpuNs\":"<<(ticks(kernel)+ticks(user))*100<<",\"elapsedNs\":"<<elapsed<<"}\n"<<std::flush;
#endif
        };
        const char *clockMode=std::getenv("LASECSIMUL_LQEMU_CLOCK");
        const bool rational=clockMode && !std::strcmp(clockMode,"rational");
        auto service=std::make_shared<CheckedCpuService>(std::filesystem::path(argv[1]),std::vector<CheckedCpuService::Core>{{"cortex-m4f",descriptor},{"cortex-m4f",descriptor}});
        LqCpuServiceTimeSample canary{};std::memset(&canary,0xa5,sizeof(canary));auto unchanged=canary;
        CHECK(service->sampleTime(0,canary)==-EBUSY && !std::memcmp(&canary,&unchanged,sizeof(canary)));
        complete([&]{return service->start();});
        unsigned samples=0;
        auto sample=[&](unsigned slot){
            auto out=unchanged;int status=service->sampleTime(slot,out);
            if(!rational){CHECK(status==-ENOTSUP && !std::memcmp(&out,&unchanged,sizeof(out)));return LqCpuServiceTimeSample{};}
            CHECK(status==0 && out.struct_size==sizeof(out) && out.core_index==slot && !out.reserved);
            CHECK(out.own.frequency_hz && out.own.denominator && out.own.phase<out.own.denominator);
            CHECK(out.global.frequency_hz==out.own.frequency_hz && out.global.denominator && out.global.phase<out.global.denominator);
            ++samples;return out;
        };
        auto initial=sample(0);if(rational)CHECK(!initial.bound && !initial.generation && !initial.session_cycles);
        CHECK(service->sampleTime(2,canary)==-EINVAL && !std::memcmp(&canary,&unchanged,sizeof(canary)));
        CHECK(service->flags()&LQ_CPU_SERVICE_MULTIPLE_CORES);
        CHECK(!(service->supportedOperations()&LQ_CPU_SERVICE_SNAPSHOT_OPS));
        CHECK(!service->supportsClock()); // this fixture creates two cores
        CHECK((service->supportedOperations()&(LQ_CPU_SERVICE_TIMER_OPS|LQ_CPU_SERVICE_IDLE_OPS))==(LQ_CPU_SERVICE_TIMER_OPS|LQ_CPU_SERVICE_IDLE_OPS));
        auto peer=binding(service,1,17,false);for(unsigned i=0;i<4;++i)CHECK(step(*peer.cpu));
        auto peerTime=sample(1);if(rational)CHECK(peerTime.bound && peerTime.generation==1 && peerTime.session_cycles==4 && peerTime.own.now_ps>initial.own.now_ps);
        uint64_t foreign=0x12345678;unsigned bits=0;int owner=0,closed=0;bool requested=false;
        int sampleOwner=0;
        std::thread thread([&]{owner=peer.cpu->getReg(0,foreign,bits);closed=service->close();requested=peer.cpu->requestExit();sampleOwner=service->sampleTime(1,canary);});thread.join();
        CHECK(owner==-EPERM && closed==-EPERM && foreign==0x12345678 && requested);
        CHECK(sampleOwner==-EPERM && !std::memcmp(&canary,&unchanged,sizeof(canary)));
        Binding old;unsigned yields=0,exceptions=0;
        for(unsigned round=1;round<=rounds;++round) {
            auto current=binding(service,0,7+round%97,throws && round==1,broken && round==1);
            auto before=sample(0);if(rational)CHECK(before.bound && before.generation==round && !before.session_cycles);
            if(old.cpu){CHECK(!old.cpu->requestExit());uint64_t canary=123;unsigned width=0;CHECK(old.cpu->getReg(0,canary,width)==-EBUSY && canary==123);old={};}
            CHECK(service->close()==-EBUSY);
            for(unsigned i=0;i<4;++i)while(!step(*current.cpu)) {
                CHECK(frontier);++yields;CHECK(peer.cpu->setReg(15,17)==0);
                for(unsigned n=0;n<8;++n)CHECK(step(*peer.cpu));
            }
            uint64_t result=0;CHECK(current.cpu->getReg(0,result,bits)==0 && result==8+round%97 && *current.writes==1);
            auto failure=current.cpu->takeCallbackFailure();CHECK(static_cast<bool>(failure)==(throws && round==1));exceptions+=!!failure;
            LqCpuIdleResult refused{123,true};CHECK(current.cpu->idle(1,refused)==(rational?-EAGAIN:-ENOTSUP) && refused.cycles==123 && refused.wakeup);
            auto after=sample(0);if(rational)CHECK(after.bound && after.generation==round && after.session_cycles==4 && after.own.now_ps>before.own.now_ps && after.global.now_ps>=before.global.now_ps);
            if(rational)expectAdvance(before,after);
            auto repeat=sample(0);if(rational)CHECK(!std::memcmp(&after,&repeat,sizeof(after)));
            complete([&]{return current.cpu->close();});CHECK(current.cpu->close()==0 && current.flash.expired());old=std::move(current);
            auto dormant=sample(0);if(rational)CHECK(!dormant.bound && dormant.generation==round && !dormant.session_cycles && dormant.own.now_ps==after.own.now_ps && dormant.own.phase==after.own.phase);
            CHECK(peer.cpu->setReg(15,11)==0 && step(*peer.cpu));
            if(!frontier){CHECK(peer.cpu->setReg(15,17)==0);for(unsigned n=0;n<3;++n)CHECK(step(*peer.cpu));}
            CHECK(peer.cpu->getReg(0,result,bits)==0 && result==18+round && *peer.writes==1 && (*peer.ram)[0]==18);
            if(argc==5 && (round%64==0 || round==rounds))resourceSample(round);
        }
        old={};complete([&]{return peer.cpu->close();});CHECK(peer.flash.expired());peer={};
        complete([&]{return service->close();});CHECK(service->closed() && service->close()==0);
        CHECK(service->start()==-EBUSY); // terminal service is not a reusable native runtime
        CHECK(service->sampleTime(0,canary)==-EBUSY && !std::memcmp(&canary,&unchanged,sizeof(canary)));
        CHECK(frontier?yields>0:yields==0);CHECK(exceptions==(throws?1u:0u));
        std::cout<<"CORE_SERVICE sessions="<<(rounds+1)<<" cores=2 reusable=1 mappingsReleased=1 busyClosePreserved=1 ownerRefused=1 frontierYields="<<yields<<" callbackExceptions="<<exceptions<<" terminalClosed=1\n";
        std::cout<<"SERVICE_TIME rational="<<rational<<" samples="<<samples<<" generationChecked="<<rounds<<" outputPreserved=1 ownerRefused=1 readOnly=1\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
