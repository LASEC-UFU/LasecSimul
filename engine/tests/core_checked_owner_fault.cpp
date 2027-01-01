// Genuine fault restoration must survive I/O replay preservation.
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include <windows.h>
#include <nlohmann/json.hpp>
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
using lasecsimul::mcu::lqemu::CheckedCpuSession;
#define CHECK(x) do{if(!(x))throw std::runtime_error("Owner fault "+std::to_string(__LINE__)+": " #x);}while(0)
static std::vector<uint8_t> read(const wchar_t* path){std::ifstream in(std::filesystem::path(path),std::ios::binary);CHECK(in);return {(std::istreambuf_iterator<char>(in)),{}};}
static std::string hex(std::span<const uint8_t> bytes){const char* digits="0123456789abcdef";std::string out;for(auto b:bytes){out+=digits[b>>4];out+=digits[b&15];}return out;}
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==6);const uint64_t quantum=std::stoull(argv[4]);CHECK(quantum==1 || quantum==64);
    auto descriptor=read(argv[2]);auto flash=std::make_shared<std::vector<uint8_t>>(read(argv[3]));flash->resize(4096);
    auto ram=std::make_shared<std::vector<uint8_t>>(128*1024);CheckedCpuSession cpu(argv[1],"cortex-m4f",descriptor,
        CheckedCpuSession::Callbacks{[](auto,auto,auto,auto&)->uint32_t{throw std::runtime_error("unexpected host read");},
            [](auto,auto,auto,auto,auto&){throw std::runtime_error("unexpected host write");}});
    CHECK(!cpu.start() && !cpu.map(0,flash,5) && !cpu.map(0x20000000,ram,7) && !cpu.reset(LQ_RESET_POWER));
    uint64_t cycles=0,instructions=0;bool slept=false;
    for(unsigned guard=0;guard<128 && !slept;++guard){LqCpuCheckedRun run{};CHECK(!cpu.run(quantum,run));
        if(auto error=cpu.takeCallbackFailure())std::rethrow_exception(error);CHECK(run.has_stop && !run.time_status);
        cycles+=run.result.cycles;instructions+=run.result.instructions;slept=run.result.stop==LQ_STOP_SLEEP;
        CHECK(slept || run.result.stop==LQ_STOP_BUDGET || run.result.stop==LQ_STOP_EXIT);
    }CHECK(slept);
    std::array<uint32_t,4> fault{};std::memcpy(fault.data(),ram->data(),sizeof(fault));
    CHECK((fault[0]&0x8200)==0x8200 && fault[1]==0x60000000 && (fault[2]&(1u<<30)) && fault[3]==3);
    std::array<uint64_t,17> regs{};for(unsigned i=0;i<17;++i){unsigned bits=0;CHECK(!cpu.getReg(i==16?25:i,regs[i],bits) && bits==32);}
    LqCpuClockState clock{};uint64_t nativeCycles=0;CHECK(!cpu.clock(clock) && !cpu.cycles(nativeCycles) && nativeCycles==cycles);
    size_t needed=0;const int size=cpu.save(nullptr,0,needed);CHECK((!size || size==-ENOSPC) && needed>288);std::vector<uint8_t> blob(needed);CHECK(!cpu.save(blob.data(),blob.size(),needed));
    nlohmann::json state{{"fault",fault},{"regs",regs},{"cycles",cycles},{"instructions",instructions},{"ramHex",hex(*ram)},{"fullSnapshotHex",hex(blob)},
        {"clock",{{"nowPs",clock.now_ps},{"phase",clock.phase},{"periodNum",clock.period_num},{"denominator",clock.denominator},{"frequencyHz",clock.frequency_hz}}}};
    std::ofstream out(std::filesystem::path(argv[5]),std::ios::binary);CHECK(out);out<<state.dump()<<'\n';CHECK(out);out.close();
    for(unsigned retry=0;;++retry){const int rc=cpu.close();if(!rc)break;CHECK((rc==-EAGAIN || rc==-EBUSY) && retry<1000);Sleep(1);}CHECK(cpu.closed());
    std::cout<<"Owner fault passed\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
