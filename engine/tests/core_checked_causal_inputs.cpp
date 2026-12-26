// Late Core producers must survive a private native rollback exactly once.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "simulation/Scheduler.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <thread>
using lasecsimul::mcu::lqemu::CheckedCpuSession;
using lasecsimul::simulation::Scheduler;
using lasecsimul::simulation::LockstepSync;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr,"Causal inputs %d: %s\n",__LINE__,#c);std::exit(1); } } while(0)
static void put(std::vector<uint8_t>& data,size_t at,uint32_t value) {
    for(unsigned i=0;i<4;++i)data[at+i]=uint8_t(value>>(i*8));
}
static uint32_t word(const std::vector<uint8_t>& data,size_t at) {
    return uint32_t(data[at])|(uint32_t(data[at+1])<<8)|(uint32_t(data[at+2])<<16)|(uint32_t(data[at+3])<<24);
}
static uint64_t reg(CheckedCpuSession& cpu,unsigned index) {
    uint64_t value=0;unsigned bits=0;CHECK(!cpu.getReg(index,value,bits) && bits==32);return value;
}
static void run(CheckedCpuSession& cpu,uint64_t count) {
    unsigned stalls=0;
    while(count){LqCpuCheckedRun r{};CHECK(!cpu.run(count,r) && !r.time_status && r.result.cycles<=count);
        CHECK(r.result.instructions==r.result.cycles);count-=r.result.cycles;
        if(!r.result.cycles)CHECK(++stalls<64);}
}
static void write(CheckedCpuSession& cpu,uint32_t address,uint32_t value) {
    const uint8_t code[]={1,0x48,2,0x49,8,0x60,0xfe,0xe7};std::vector<uint8_t> literal(8);
    put(literal,0,value);put(literal,4,address);
    CHECK(!cpu.debugAccess(0x600,const_cast<uint8_t*>(code),sizeof(code),true));
    CHECK(!cpu.debugAccess(0x608,literal.data(),8,true) && !cpu.setReg(15,0x601));run(cpu,3);
}
int wmain(int argc,wchar_t** argv) {
    CHECK(argc==6);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    const uint64_t hz=std::wcstoull(argv[3],nullptr,10);
    const std::wstring mode=argv[4];const bool probe=mode!=L"baseline",cancel=mode==L"cancel";
    CHECK(mode==L"baseline" || mode==L"probe" || cancel);
    CHECK(hz==12000000 || hz==16000000 || hz==168000000);
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> chip((std::istreambuf_iterator<char>(input)),{});CHECK(!chip.empty());
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    put(*flash,0,0x2001f000);put(*flash,4,0x101);put(*flash,60,0x201);put(*flash,84,0x241);
    // Every loop consumes the DMA-style producer word at SRAM + 64.
    const uint8_t loop[]={0,0x20,4,0x49,0x0b,0x6c,1,0x30,0xc0,0x18,8,0x60,0xfa,0xe7},systick[]={1,0x36,0x70,0x47};
    // External IRQ 5 increments R7 and writes it to the host GPIO register.
    const uint8_t irq[]={1,0x37,3,0x4a,0x17,0x60,0x70,0x47};
    std::memcpy(flash->data()+0x100,loop,sizeof(loop));put(*flash,0x114,0x20000000);
    std::memcpy(flash->data()+0x200,systick,sizeof(systick));std::memcpy(flash->data()+0x240,irq,sizeof(irq));put(*flash,0x250,0x40000000);
    bool insideProbe=false,clearIrq=false;unsigned mmio=0,producers=0,observers=0,rollbacks=0;uint64_t done=0;
    Scheduler scheduler(1,[]{return false;});
    std::ofstream trace(std::filesystem::path(argv[5]),std::ios::binary);CHECK(trace);
    auto record=[&](uint64_t value){trace.write(reinterpret_cast<const char*>(&value),sizeof(value));CHECK(trace);};
    CheckedCpuSession cpu(argv[1],"cortex-m4f",chip,{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected read");},
        [&](uint32_t address,uint32_t value,unsigned size,uint64_t at,LqMmioResult&){
            CHECK(!insideProbe && address==0x40000000 && size==4 && value==mmio+1);
            ++mmio;clearIrq=true;record(0x4d4d494f);record(scheduler.nowNs());record(at);record(value);
        }});
    CHECK(!cpu.start() && cpu.supportsCheckpoint());
    CHECK(!cpu.map(0,flash,5) && !cpu.map(0x20000000,ram,7) && !cpu.mapMmio(0x40000000,4,3) && !cpu.reset(LQ_RESET_POWER));
    LqCpuClockState clock{};CHECK(!cpu.setFrequency(hz,clock));
    write(cpu,0xe000e100,1u<<5);write(cpu,0xe000e014,127);write(cpu,0xe000e018,0);write(cpu,0xe000e010,7);
    CHECK(!cpu.setReg(15,0x101));run(cpu,5);
    uint64_t start=0;CHECK(!cpu.cycles(start) && start==17);
    LqCpuCheckpointState initial{};CHECK(!cpu.checkpoint(initial));
    const auto saved=*ram;std::array<uint64_t,16> savedRegs{};for(unsigned i=0;i<16;++i)savedRegs[i]=reg(cpu,i);
    auto edge=[&](uint64_t n){return ((start+n)*1000000000+hz-1)/hz-(start*1000000000+hz-1)/hz;};
    auto snapshot=[&](uint64_t tag,bool full){
        CHECK(!insideProbe);LqCpuCheckpointState state{};CHECK(!cpu.checkpoint(state) && !state.token && !(state.flags&LQ_CPU_CHECKPOINT_ACTIVE));
        record(tag);record(scheduler.nowNs());record(done);record(state.current_cycles);record(uint64_t(state.own.now_ps));record(state.own.phase);
        for(unsigned i=0;i<16;++i)record(reg(cpu,i));
        const size_t bytes=full?ram->size():80;record(bytes);
        trace.write(reinterpret_cast<const char*>(ram->data()),std::streamsize(bytes));CHECK(trace);
    };
    auto queueInputs=[&]{
        for(uint64_t n:{41u,83u}) {
            scheduler.scheduleAt(edge(n),[&,n]{
                CHECK(!insideProbe && done==n-1);++producers;CHECK(!cpu.setIrq(5,true));
                record(0x495251);record(scheduler.nowNs());record(n);
            },LockstepSync::Hard);
            scheduler.scheduleAt(edge(n),[&,n]{
                CHECK(!insideProbe && done==n-1);++producers;
                put(*ram,64,uint32_t(n*17));CHECK(!cpu.invalidate(0x20000040,4));
                record(0x444d41);record(scheduler.nowNs());record(word(*ram,64));
            },LockstepSync::Hard);
            scheduler.scheduleAt(edge(n),[&,n]{
                CHECK(!insideProbe && done==n-1 && word(*ram,64)==n*17);++observers;snapshot(0x5155494554,true);
            },LockstepSync::Quiet);
        }
    };
    std::shared_ptr<Scheduler::Timer> pump;
    pump=Scheduler::makeSettledTimer([&]{
        CHECK(scheduler.nowNs()==edge(done+1));
        run(cpu,1);++done;
        if(clearIrq){CHECK(!cpu.setIrq(5,false));clearIrq=false;}
        snapshot(0x435055,false);
        if(done<384)scheduler.setTimer(pump,edge(done+1),LockstepSync::Soft,done+1);
    });
    // The fence can outlive an exceptional return from this callback.
    auto opened=std::make_shared<LqCpuCheckpointState>();
    auto open=Scheduler::makeSettledTimer([&,opened]{
        uint64_t rollbackToken=0;
        if(probe) {
            rollbackToken=scheduler.guardSpeculation([&,opened]{
                if(!opened->token)return;
                LqCpuCheckpointResolution r{sizeof(r),0,opened->generation,opened->token,0};LqCpuCheckpointState out{};
                CHECK(!cpu.resolveCheckpoint(r,out));insideProbe=false;++rollbacks;
                CHECK(*ram==saved && !std::memcmp(&out.own,&initial.own,sizeof(out.own)));
                for(unsigned i=0;i<16;++i)CHECK(reg(cpu,i)==savedRegs[i]);
            });
            const auto frontier=scheduler.speculationFrontier(rollbackToken,edge(80));
            CHECK(!frontier.invalidated() && frontier.openedNs==0 && frontier.deadlineNs==edge(80));
            LqCpuCheckpointConfig c{sizeof(c),LQ_CPU_CHECKPOINT_EXPERIMENTAL,initial.generation,16*1024*1024,0,0};
            CHECK(!cpu.beginCheckpoint(c,*opened) && opened->maximum_cycles==123);insideProbe=true;run(cpu,80);
            CHECK(*ram!=saved && reg(cpu,0)!=savedRegs[0]);
        }
        // All three modes enqueue from a producer thread at this FIFO point.
        // In the speculative modes, its work arrives after native CPU/RAM
        // have already passed both the first IRQ and the first DMA deadline.
        std::thread producer([&]{queueInputs();if(cancel)CHECK(cpu.requestExit());});producer.join();
        if(probe){
            const auto frontier=scheduler.speculationFrontier(rollbackToken,edge(80));
            CHECK(frontier.invalidated() && frontier.deadlineNs==edge(41));
            CHECK((frontier.changes&(Scheduler::SpeculationQueueChanged|Scheduler::SpeculationWorkArrived))==
                (Scheduler::SpeculationQueueChanged|Scheduler::SpeculationWorkArrived));
        }
        scheduler.setTimer(pump,edge(1),LockstepSync::Soft,1);
        // Resolve after observing invalidation, before accepting any input.
        if(probe)scheduler.rollbackSpeculation(rollbackToken);
    });
    scheduler.setTimer(open,0,LockstepSync::Soft,1);
    scheduler.runUntil(edge(384));
    CHECK(done==384 && producers==4 && observers==2 && mmio==2 && reg(cpu,7)==2 && rollbacks==(probe?1u:0u));
    CHECK(word(*ram,64)==83*17 && reg(cpu,3)==83*17);snapshot(0x46494e414c,true);trace.close();CHECK(trace);
    LqCpuCheckpointState final{};CHECK(!cpu.checkpoint(final));
    std::printf("causalInputs={\"cycles\":%llu,\"coreNs\":%llu,\"ownPs\":%lld,\"phase\":%llu,\"irqCount\":%llu,\"systickCount\":%llu,\"mmio\":%u,\"producers\":%u,\"observers\":%u}\n",
        (unsigned long long)final.current_cycles,(unsigned long long)scheduler.nowNs(),(long long)final.own.now_ps,
        (unsigned long long)final.own.phase,(unsigned long long)reg(cpu,7),(unsigned long long)reg(cpu,6),mmio,producers,observers);
    for(unsigned i=0;i<1000;++i){const int rc=cpu.close();if(!rc){std::puts("Causal input replay passed");return 0;}
        CHECK(rc==-EAGAIN || rc==-EBUSY);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    CHECK(false);return 1;
}
