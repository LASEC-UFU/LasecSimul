// Core Session -> optional native checkpoint capability, no test hooks.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuSession.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cwchar>
#include <stdexcept>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <thread>
#include <chrono>
using lasecsimul::mcu::lqemu::CheckedCpuSession;
#define VERIFY(c) do{if(!(c)){std::fprintf(stderr,"Core checkpoint check %d: %s\n",__LINE__,#c);std::exit(1);}}while(0)
static_assert(sizeof(LqCpuCheckpointConfig)==32 && sizeof(LqCpuCheckpointResolution)==32);
static_assert(sizeof(LqCpuCheckpointState)==144 && sizeof(LqCpuCheckpointApi)==40);
static void put32(std::vector<uint8_t>& data,size_t at,uint32_t value)
{for(unsigned i=0;i<4;++i)data[at+i]=uint8_t(value>>(i*8));}
static uint64_t reg(CheckedCpuSession& s,unsigned r)
{uint64_t value=0;unsigned bits=0;VERIFY(!s.getReg(r,value,bits) && bits==32);return value;}
static uint64_t cycles(CheckedCpuSession& s)
{uint64_t value=0;VERIFY(!s.cycles(value));return value;}
static void closeSession(CheckedCpuSession& s)
{
    for(unsigned retry=0;retry<1000;++retry){const int status=s.close();if(!status)return;
        VERIFY(status==-EAGAIN || status==-EBUSY);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    throw std::runtime_error("Core checkpoint close did not drain");
}
static void run(CheckedCpuSession& s,uint64_t count,uint64_t quantum=4096)
{
    uint64_t done=0;unsigned stalls=0;
    while(done<count){LqCpuCheckedRun result{};VERIFY(!s.run(std::min(count-done,quantum),result) && result.has_stop && !result.time_status);
        VERIFY(result.result.cycles==result.result.instructions && result.result.cycles<=count-done);
        done+=result.result.cycles;if(!result.result.cycles)VERIFY(++stalls<64);}
}
static bool same(LqCpuClockState a,LqCpuClockState b)
{return a.now_ps==b.now_ps && a.period_num==b.period_num && a.denominator==b.denominator && a.phase==b.phase && a.frequency_hz==b.frequency_hz;}
template<class Action>static void refusal(Action action,int expected)
{LqCpuCheckpointState out,before;std::memset(&out,0xa5,sizeof(out));std::memcpy(&before,&out,sizeof(out));VERIFY(action(out)==expected && !std::memcmp(&out,&before,sizeof(out)));}
static void write32(CheckedCpuSession& s,uint32_t address,uint32_t value)
{
    uint8_t code[]={1,0x48,2,0x49,8,0x60,0xfe,0xe7},literal[8];
    for(unsigned i=0;i<4;++i){literal[i]=uint8_t(value>>(i*8));literal[i+4]=uint8_t(address>>(i*8));}
    VERIFY(!s.debugAccess(0x600,code,sizeof(code),true) && !s.debugAccess(0x608,literal,8,true) && !s.setReg(15,0x601));run(s,3);
}
int wmain(int argc,wchar_t** argv)
{
    VERIFY(argc==6);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(input)),{});VERIFY(!descriptor.empty());
    const bool reject=std::wcscmp(argv[4],L"reject")==0,absent=std::wcscmp(argv[4],L"absent")==0;
    const bool baseline=std::wcscmp(argv[4],L"baseline")==0,commit=std::wcscmp(argv[4],L"commit")==0;
    VERIFY(reject || absent || baseline || commit || !std::wcscmp(argv[4],L"abort"));
    const uint64_t hz=std::wcstoull(argv[3],nullptr,10);VERIFY(hz==12000000 || hz==16000000 || hz==168000000);
    bool callbackRefused=false;CheckedCpuSession* current=nullptr;
    CheckedCpuSession s(argv[1],"cortex-m4f",descriptor,{
        [&](uint32_t,unsigned,uint64_t,LqMmioResult&){LqCpuCheckpointState out,before;std::memset(&out,0xa5,sizeof(out));before=out;
            VERIFY(current && current->checkpoint(out)<0 && !std::memcmp(&out,&before,sizeof(out)));callbackRefused=true;return uint32_t(55);},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){throw std::runtime_error("unexpected MMIO write");}});
    current=&s;VERIFY(!s.supportsCheckpoint());
    if(reject){bool refused=false;try{(void)s.start();}catch(const std::runtime_error& e){refused=std::string(e.what()).find("checkpoint capability")!=std::string::npos;}
        VERIFY(refused && s.closed());std::puts("Core checkpoint metadata rejected before create");return 0;}
    VERIFY(!s.start());
    if(absent){VERIFY(!s.supportsCheckpoint());LqCpuCheckpointConfig c{};LqCpuCheckpointResolution r{};
        refusal([&](auto& out){return s.checkpoint(out);},-ENOTSUP);
        refusal([&](auto& out){return s.beginCheckpoint(c,out);},-ENOTSUP);
        refusal([&](auto& out){return s.resolveCheckpoint(r,out);},-ENOTSUP);
        closeSession(s);std::puts("Core checkpoint absent capability preserved outputs");return 0;}
    VERIFY(s.supportsCheckpoint());
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    put32(*flash,0,0x2001f000);put32(*flash,4,0x101);put32(*flash,60,0x201);
    const uint8_t main_code[]={0,0x20,3,0x49,1,0x30,8,0x60,0xfc,0xe7},handler[]={1,0x36,0x70,0x47};
    std::memcpy(flash->data()+0x100,main_code,sizeof(main_code));put32(*flash,0x110,0x20000000);std::memcpy(flash->data()+0x200,handler,sizeof(handler));
    VERIFY(!s.map(0,flash,5) && !s.map(0x20000000,ram,7) && !s.mapMmio(0x40000000,4,3) && !s.reset(LQ_RESET_POWER));
    LqCpuClockState clock{};VERIFY(!s.setFrequency(hz,clock));
    write32(s,0xe000e014,127);write32(s,0xe000e018,0);write32(s,0xe000e010,7);VERIFY(!s.setReg(15,0x101));run(s,5);
    const uint64_t start=cycles(s);VERIFY(start==14 && !reg(s,6));
    LqCpuCheckpointState idle{};VERIFY(!s.checkpoint(idle) && idle.struct_size==sizeof(idle) && idle.generation && !idle.flags && !idle.token && !idle.reserved);
    LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,idle.generation,16*1024*1024,0,0};
    auto invalid=config;invalid.struct_size=0;refusal([&](auto& out){return s.beginCheckpoint(invalid,out);},-EINVAL);
    invalid=config;invalid.flags=0;refusal([&](auto& out){return s.beginCheckpoint(invalid,out);},-EINVAL);
    invalid=config;++invalid.generation;refusal([&](auto& out){return s.beginCheckpoint(invalid,out);},-EINVAL);
    invalid=config;invalid.reserved0=1;refusal([&](auto& out){return s.beginCheckpoint(invalid,out);},-EINVAL);
    invalid=config;invalid.memory_limit=1;refusal([&](auto& out){return s.beginCheckpoint(invalid,out);},-ENOSPC);
    uint64_t accepted=0;
    if(!baseline){
        const auto saved_ram=*ram;uint64_t saved_regs[16];for(unsigned i=0;i<16;++i)saved_regs[i]=reg(s,i);
        LqCpuCheckpointState opened{};VERIFY(!s.beginCheckpoint(config,opened));
        VERIFY(opened.flags==(LQ_CPU_CHECKPOINT_ACTIVE|LQ_CPU_CHECKPOINT_TIMER_BOUNDED) && opened.token && opened.generation==idle.generation && opened.start_cycles==start && opened.current_cycles==start && opened.maximum_cycles==123 && opened.deadline_ns>=0 && same(opened.origin,opened.own));
        refusal([&](auto& out){return s.beginCheckpoint(config,out);},-EBUSY);VERIFY(s.close()==-EBUSY && !s.closed());
        LqCpuCheckpointResolution resolution{sizeof(resolution),uint32_t(commit),opened.generation,opened.token,0};
        auto bad=resolution;++bad.token;refusal([&](auto& out){return s.resolveCheckpoint(bad,out);},-EINVAL);
        bad=resolution;++bad.generation;refusal([&](auto& out){return s.resolveCheckpoint(bad,out);},-EINVAL);
        bad=resolution;bad.commit=2;refusal([&](auto& out){return s.resolveCheckpoint(bad,out);},-EINVAL);
        run(s,opened.maximum_cycles);LqCpuCheckpointState preview{};VERIFY(!s.checkpoint(preview));
        VERIFY(preview.current_cycles==start+opened.maximum_cycles && preview.own.now_ps>preview.origin.now_ps && !reg(s,6));
        LqCpuCheckedRun blocked{};VERIFY(!s.run(1,blocked) && !blocked.time_status && !blocked.result.instructions);
        std::thread foreign([&]{VERIFY(!s.supportsCheckpoint());refusal([&](auto& out){return s.checkpoint(out);},-EPERM);
            refusal([&](auto& out){return s.resolveCheckpoint(resolution,out);},-EPERM);VERIFY(s.requestExit());});foreign.join();
        LqCpuCheckpointState resolved{};VERIFY(!s.resolveCheckpoint(resolution,resolved) &&
            resolved.flags==(commit?LQ_CPU_CHECKPOINT_IRQ_LINE:0u) && !resolved.token && resolved.generation==opened.generation);
        refusal([&](auto& out){return s.resolveCheckpoint(resolution,out);},-EINVAL);
        if(commit){VERIFY(same(resolved.own,preview.own));accepted=opened.maximum_cycles;}
        else{VERIFY(same(resolved.own,opened.origin) && cycles(s)==start && *ram==saved_ram);
            for(unsigned i=0;i<16;++i)VERIFY(reg(s,i)==saved_regs[i]);}
    }
    run(s,700-accepted,baseline?1:4096);VERIFY(cycles(s)==714 && reg(s,6)==5 && !s.checkpoint(idle));
    std::printf("coreCheckpointState={\"cycles\":%llu,\"ownPs\":%lld,\"phase\":%llu,\"denominator\":%llu,\"regs\":[",
        (unsigned long long)cycles(s),(long long)idle.own.now_ps,(unsigned long long)idle.own.phase,(unsigned long long)idle.own.denominator);
    for(unsigned i=0;i<16;++i)std::printf("%s%llu",i?",":"",(unsigned long long)reg(s,i));
    std::puts("]}");
    std::ofstream output(std::filesystem::path(argv[5]),std::ios::binary);output.write(reinterpret_cast<const char*>(ram->data()),std::streamsize(ram->size()));output.close();VERIFY(output);
    const uint8_t read_code[]={1,0x49,8,0x68,0xfe,0xe7};uint32_t address=0x40000000;
    VERIFY(!s.debugAccess(0x700,const_cast<uint8_t*>(read_code),sizeof(read_code),true) && !s.debugAccess(0x708,&address,4,true) && !s.setReg(15,0x701));run(s,2);
    VERIFY(callbackRefused && !s.takeCallbackFailure());
    const uint64_t previous_generation=idle.generation;VERIFY(!s.reset(LQ_RESET_POWER));LqCpuCheckedRun ready{};VERIFY(!s.run(0,ready) && !ready.time_status);
    VERIFY(!s.checkpoint(idle) && idle.generation!=previous_generation);
    refusal([&](auto& out){return s.beginCheckpoint(config,out);},-EINVAL);
    closeSession(s);VERIFY(s.closed() && !s.supportsCheckpoint());
    std::puts("Core checkpoint owner/thread/reentry/generation guards passed");return 0;
}
