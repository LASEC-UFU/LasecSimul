// Real native CPU rollback at the Scheduler's accepted-state boundary.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "simulation/Scheduler.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
using lasecsimul::mcu::lqemu::CheckedCpuSession;
using lasecsimul::simulation::Scheduler;
using lasecsimul::simulation::LockstepSync;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr,"Scheduler checkpoint %d: %s\n",__LINE__,#c); std::exit(1); } } while(0)
template<class F> static void rejected(F action) {
    bool caught=false; try { action(); } catch(const std::logic_error&) { caught=true; } CHECK(caught);
}
static void put(std::vector<uint8_t>& bytes,size_t at,uint32_t value) {
    for(unsigned i=0;i<4;++i) bytes[at+i]=uint8_t(value>>(i*8));
}
struct Cpu {
    CheckedCpuSession session;
    std::shared_ptr<std::vector<uint8_t>> flash=std::make_shared<std::vector<uint8_t>>(4096);
    std::shared_ptr<std::vector<uint8_t>> ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    LqCpuCheckpointState idle{},opened{};
    std::vector<uint8_t> saved;
    std::array<uint64_t,16> regs{};
    explicit Cpu(const wchar_t* dll,const std::vector<uint8_t>& chip,uint64_t hz)
        : session(dll,"cortex-m4f",chip,{
            [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected MMIO read");},
            [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){throw std::runtime_error("unexpected MMIO write");}}) {
        CHECK(!session.start() && session.supportsCheckpoint());
        put(*flash,0,0x2001f000);put(*flash,4,0x101);put(*flash,60,0x201);
        const uint8_t code[]={0,0x20,3,0x49,1,0x30,8,0x60,0xfc,0xe7},handler[]={1,0x36,0x70,0x47};
        std::memcpy(flash->data()+0x100,code,sizeof(code));put(*flash,0x110,0x20000000);
        std::memcpy(flash->data()+0x200,handler,sizeof(handler));
        CHECK(!session.map(0,flash,5) && !session.map(0x20000000,ram,7) && !session.reset(LQ_RESET_POWER));
        LqCpuClockState clock{};CHECK(!session.setFrequency(hz,clock));
        write(0xe000e014,127);write(0xe000e018,0);write(0xe000e010,7);
        CHECK(!session.setReg(15,0x101));run(5);
        CHECK(!session.checkpoint(idle) && idle.current_cycles==14);
        saved=*ram;for(unsigned i=0;i<16;++i) regs[i]=reg(i);
    }
    uint64_t reg(unsigned r) {
        uint64_t value=0;unsigned bits=0;CHECK(!session.getReg(r,value,bits) && bits==32);return value;
    }
    void run(uint64_t count,uint64_t quantum=4096) {
        unsigned stalls=0;
        while(count) { LqCpuCheckedRun result{};CHECK(!session.run(std::min(count,quantum),result) && !result.time_status);
            CHECK(result.result.cycles<=count);count-=result.result.cycles;
            if(!result.result.cycles) CHECK(++stalls<64);
        }
    }
    void write(uint32_t address,uint32_t value) {
        const uint8_t code[]={1,0x48,2,0x49,8,0x60,0xfe,0xe7};std::vector<uint8_t> literal(8);
        put(literal,0,value);put(literal,4,address);
        CHECK(!session.debugAccess(0x600,const_cast<uint8_t*>(code),sizeof(code),true));
        CHECK(!session.debugAccess(0x608,literal.data(),literal.size(),true) && !session.setReg(15,0x601));run(3);
    }
    void speculate() {
        LqCpuCheckpointConfig c{sizeof(c),LQ_CPU_CHECKPOINT_EXPERIMENTAL,idle.generation,16*1024*1024,0,0};
        CHECK(!session.beginCheckpoint(c,opened) && opened.maximum_cycles==123);run(32);
        CHECK(*ram!=saved && reg(0)!=regs[0]);
    }
    void rollback() {
        if(!opened.token) return;
        LqCpuCheckpointResolution r{sizeof(r),0,opened.generation,opened.token,0};
        LqCpuCheckpointState state{};CHECK(!session.resolveCheckpoint(r,state));opened={};accepted();
    }
    void accepted() {
        CHECK(*ram==saved);for(unsigned i=0;i<16;++i) CHECK(reg(i)==regs[i]);
        LqCpuCheckpointState state{};CHECK(!session.checkpoint(state) && !state.flags && !state.token);
        CHECK(state.current_cycles==idle.current_cycles && !std::memcmp(&state.own,&idle.own,sizeof(idle.own)));
    }
    void finish(const wchar_t* output,bool baseline) {
        accepted();run(700,baseline?1:4096);CHECK(reg(6)==5);
        LqCpuCheckpointState state{};CHECK(!session.checkpoint(state) && state.current_cycles==714);
        std::printf("schedulerCheckpointState={\"cycles\":714,\"ownPs\":%lld,\"phase\":%llu,\"regs\":[",
            (long long)state.own.now_ps,(unsigned long long)state.own.phase);
        for(unsigned i=0;i<16;++i) std::printf("%s%llu",i?",":"",(unsigned long long)reg(i));std::puts("]}");
        std::ofstream file(std::filesystem::path(output),std::ios::binary);
        file.write(reinterpret_cast<const char*>(ram->data()),std::streamsize(ram->size()));file.close();CHECK(file);
        for(unsigned i=0;i<1000;++i) { int rc=session.close();if(!rc) return;
            CHECK(rc==-EAGAIN || rc==-EBUSY);std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
        CHECK(false);
    }
};
int wmain(int argc,wchar_t** argv) {
    CHECK(argc==6);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> chip((std::istreambuf_iterator<char>(file)),{});CHECK(!chip.empty());
    const uint64_t hz=std::wcstoull(argv[3],nullptr,10);const std::wstring mode=argv[4];
    const bool worker=mode==L"worker";
    std::unique_ptr<Cpu> cpu;
    unsigned observations=0,rollbacks=0,solverCalls=0;uint64_t token=0;
    unsigned rollbackFailures=mode==L"retry"?2u:0u;Scheduler* active=nullptr;
    Scheduler scheduler(1,[&]{if(cpu){cpu->accepted();++observations;}
        ++solverCalls;active->dirtySet().clear();return false;});active=&scheduler;
    const auto observe=[&]{if(cpu){cpu->accepted();++observations;}};
    scheduler.setCommandDrainCallback(observe);
    scheduler.setTimeStepCallbacks([&](auto,auto){observe();},[&](auto,auto,auto){observe();return Scheduler::TimeStepDecision{};});
    scheduler.setStableStepCallback([&](auto){observe();});scheduler.setAcceptedInputsCallback([&](auto){observe();});
    scheduler.setBeforeExecutionCallback(observe);
    scheduler.setArtifactPort({observe,{},{},{},{}});
    scheduler.setFlowControlCallback([&]{observe();return true;});
    rejected([&]{scheduler.guardSpeculation([]{});});
    if(!worker) cpu=std::make_unique<Cpu>(argv[1],chip,hz);
    auto timer=Scheduler::makeSettledTimer([&]{
        if(worker) cpu=std::make_unique<Cpu>(argv[1],chip,hz);
        cpu->accepted();scheduler.markDirty(0);
        if(mode!=L"baseline") {
            token=scheduler.guardSpeculation([&]{
                ++rollbacks;
                rejected([&]{scheduler.runUntil(0);});
                if(rollbackFailures){--rollbackFailures;throw std::runtime_error("injected rollback failure");}
                cpu->rollback();
            });
            rejected([&]{scheduler.guardSpeculation([]{});});
            cpu->speculate();
            std::thread foreign([&]{rejected([&]{scheduler.rollbackSpeculation(token);});
                rejected([&]{scheduler.guardSpeculation([]{});});});foreign.join();
            rejected([&]{scheduler.rollbackSpeculation(token+1);});
            if(mode==L"explicit") scheduler.rollbackSpeculation(token);
            if(mode==L"throw") throw std::runtime_error("injected callback failure");
            if(mode==L"reenter") scheduler.runUntil(0);
            if(mode==L"stop") scheduler.stop();
            if(mode==L"reset") {
                const auto old=token;scheduler.reset();
                token=scheduler.guardSpeculation([&]{++rollbacks;cpu->rollback();});
                CHECK(token>old);cpu->speculate();
            }
        }
        if(worker) scheduler.pause();
    });
    auto observer=Scheduler::makeSettledTimer([&]{observe();});
    scheduler.setTimer(timer,0,LockstepSync::Soft,1);
    scheduler.setTimer(observer,0,LockstepSync::Quiet,1);
    scheduler.scheduleEvent(0,[&]{observe();rejected([&]{scheduler.guardSpeculation([]{});});});
    scheduler.scheduleEvent(0,uint32_t(0));
    scheduler.scheduleEvent(1,[&]{observe();},LockstepSync::Hard);
    if(worker) {
        scheduler.setRestCallback(observe);
        scheduler.start();
        // The owner task runs only after the settled callback and its fence.
        scheduler.submitOwnerTask([&]{observe();}).get();
        for(unsigned i=0;!scheduler.isPaused() && i<1000;++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        CHECK(scheduler.isPaused());
        scheduler.submitOwnerTask([&]{observe();cpu->finish(argv[5],false);cpu.reset();}).get();
        scheduler.stop();
    } else {
        bool thrown=false;try{scheduler.runUntil(1);}catch(const std::runtime_error&){thrown=true;}
        CHECK(thrown==(mode==L"throw" || mode==L"retry"));
        if(mode==L"retry") {
            CHECK(cpu->opened.token);const auto before=observations;
            bool failed=false;try{scheduler.runUntil(1);}catch(const std::runtime_error&){failed=true;}
            CHECK(failed && observations==before && cpu->opened.token);scheduler.runUntil(1);
        }
        observe();
        if(mode!=L"baseline") rejected([&]{scheduler.rollbackSpeculation(token);});
        scheduler.setCommandDrainCallback({});cpu->finish(argv[5],mode==L"baseline");
    }
    CHECK(observations && solverCalls && rollbacks==(mode==L"baseline"?0u:mode==L"retry"?3u:mode==L"reset"?2u:1u));
    scheduler.setCommandDrainCallback({});scheduler.setRestCallback({});
    std::printf("Scheduler checkpoint fence passed: observations=%u rollbackCalls=%u\n",observations,rollbacks);
    return 0;
}
