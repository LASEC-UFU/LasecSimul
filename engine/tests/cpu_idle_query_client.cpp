// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <numeric>
#include <thread>
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
static void put(std::vector<uint8_t>& b,unsigned p,uint32_t n){for(unsigned i=0;i<4;++i)b.at(p+i)=static_cast<uint8_t>(n>>(8*i));}
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==5);const uint64_t hz=std::stoull(argv[3]);const bool refused=std::wstring(argv[4])!=L"normal";
    std::ifstream f(std::filesystem::path(argv[2]),std::ios::binary);CHECK(f.good());std::vector<uint8_t> descriptor{std::istreambuf_iterator<char>(f),{}};
    CheckedCpuSession cpu(argv[1],"cortex-m4f",descriptor,{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected external MMIO");},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){throw std::runtime_error("unexpected external MMIO");}});
    CHECK(cpu.start()==0);auto rom=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(4096);
    put(*rom,0,0x20000ffc);put(*rom,4,0x101);put(*rom,60,0x201);(*rom)[0x100]=0x30;(*rom)[0x101]=0xbf;(*rom)[0x200]=0x70;(*rom)[0x201]=0x47;
    CHECK(cpu.map(0,rom,5)==0 && cpu.map(0x20000000,ram,7)==0 && cpu.reset(LQ_RESET_POWER)==0);
    LqCpuIdleState state;std::memset(&state,0xa5,sizeof(state));std::array<uint8_t,sizeof(state)> pattern;std::memcpy(pattern.data(),&state,sizeof(state));
    if(refused){CHECK(cpu.queryIdle(state)==-ENOTSUP && !std::memcmp(&state,pattern.data(),sizeof(state)));}
    else {CHECK(cpu.queryIdle(state)==0 && !state.sleeping && state.own.now_ps==0);
        auto run=[&](unsigned instructions){unsigned done=0;for(unsigned i=0;i<64 && done<instructions;++i){LqCpuCheckedRun r{};
            CHECK(cpu.run(instructions-done,r)==0 && r.has_stop && !r.time_status);done+=static_cast<unsigned>(r.result.instructions);
            CHECK(r.result.instructions==r.result.cycles && done<=instructions);}CHECK(done==instructions);};
        auto write=[&](uint32_t address,uint32_t value){std::array<uint8_t,16> code{1,0x48,2,0x49,8,0x60,0xfe,0xe7};
            for(unsigned i=0;i<4;++i){code[8+i]=static_cast<uint8_t>(value>>(8*i));code[12+i]=static_cast<uint8_t>(address>>(8*i));}
            CHECK(cpu.debugAccess(0x300,code.data(),code.size(),true)==0 && cpu.setReg(15,0x301)==0);run(3);};
        write(0xe000e014,15);write(0xe000e018,0);write(0xe000e010,7);CHECK(cpu.setReg(15,0x101)==0);run(1);
        uint64_t cycles=0,pc=0;unsigned bits=0;CHECK(cpu.cycles(cycles)==0 && cycles==10 && cpu.getReg(15,pc,bits)==0);
        CHECK(cpu.queryIdle(state)==0 && state.sleeping && state.deadline_ps!=INT64_MAX);
        LqCpuClockState own{};CHECK(cpu.clock(own)==0 && own.now_ps==state.own.now_ps && own.phase==state.own.phase && own.denominator==state.own.denominator);
        const uint64_t gcd=std::gcd(uint64_t(1000000000000ULL),hz),period=1000000000000ULL/gcd,denominator=hz/gcd;
        CHECK(state.own.period_num==period && state.own.denominator==denominator && state.own.frequency_hz==hz);
        CHECK(state.own.now_ps==static_cast<int64_t>(cycles*period/denominator) && state.own.phase==(cycles*period)%denominator);
        if(hz==12000000)CHECK(state.own.phase!=0);
        const auto deadline=state.deadline_ps;const auto phase=state.own.phase;
        for(unsigned i=0;i<16;++i){LqCpuIdleState again{};uint64_t n=0,p=0;
            CHECK(cpu.queryIdle(again)==0 && again.own.now_ps==state.own.now_ps && again.own.phase==phase && again.deadline_ps==deadline && again.sleeping);
            CHECK(cpu.cycles(n)==0 && n==cycles && cpu.getReg(15,p,bits)==0 && p==pc);}
        std::exception_ptr failure;std::thread foreign([&]{try{LqCpuIdleState other;std::memset(&other,0xa5,sizeof(other));
            CHECK(cpu.queryIdle(other)==-EPERM && !std::memcmp(&other,pattern.data(),sizeof(other)));}catch(...){failure=std::current_exception();}});foreign.join();if(failure)std::rethrow_exception(failure);
        CHECK(deadline>own.now_ps);const uint64_t numerator=static_cast<uint64_t>(deadline-own.now_ps)*own.denominator-own.phase;
        const uint64_t expected=(numerator+own.period_num-1)/own.period_num;CHECK(expected && expected<100);
        LqCpuIdleResult idle{};CHECK(cpu.idle(100,idle)==0 && idle.cycles==expected && idle.wakeup);
        CHECK(cpu.queryIdle(state)==0 && !state.sleeping);uint64_t nowCycles=0;CHECK(cpu.cycles(nowCycles)==0 && nowCycles==cycles+expected);
        std::cout<<"idleQuery hz="<<hz<<" phase="<<phase<<" deadlinePs="<<deadline<<" idleCycles="<<expected<<" readonly=16 predictedWake=exact foreign=refused\n";
    }
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(5);for(;;){const int s=cpu.close();if(!s)break;CHECK((s==-EAGAIN || s==-EBUSY) && std::chrono::steady_clock::now()<end);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    CHECK(cpu.closed());if(refused)std::cout<<"idleQuery unsupported=1 outputs=preserved closed=1\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
