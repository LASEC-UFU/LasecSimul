// Independent public snapshot sections cover FPU, system state and faults.
// SPDX-License-Identifier: GPL-3.0-or-later
#define wmain previous_checkpoint_wmain
#include "core_checked_checkpoint_api.cpp"
#undef wmain
#include "fixtures/compact_frame_payload.hpp"
#include <array>
static std::vector<uint8_t> frameSections(CheckedCpuSession& cpu)
{
    size_t needed=0;const int query=cpu.save(nullptr,0,needed);VERIFY((!query || query==-ENOSPC) && needed>288);
    std::vector<uint8_t> data(needed);VERIFY(!cpu.save(data.data(),data.size(),needed) && needed==data.size());
    // v2's 288-byte envelope contains raw-work diagnostics, which intentionally
    // survive rollback. Compare every public CPU/controller section instead.
    VERIFY(!std::memcmp(data.data(),"LQARMSS",7) && data[8]==0 && data[9]==0 && data[10]==0 && data[11]==2);
    VERIFY(data[16]==0 && data[17]==0 && data[18]==1 && data[19]==32);
    return {data.begin()+288,data.end()};
}
static std::vector<uint8_t> frameFpu(const std::vector<uint8_t>& sections)
{
    const uint8_t prefix[]={5,7,'c','p','u','/','v','f','p',0,0,0,3};
    const auto at=std::search(sections.begin(),sections.end(),std::begin(prefix),std::end(prefix));
    VERIFY(at!=sections.end() && size_t(sections.end()-at)>=sizeof(prefix)+576);
    return {at+sizeof(prefix),at+sizeof(prefix)+576};
}
static unsigned frameRun(CheckedCpuSession& cpu,uint64_t units)
{
    unsigned stalls=0;LqStop last=LQ_STOP_BUDGET;
    while(units){LqCpuCheckedRun r{};VERIFY(!cpu.run(units,r) && r.has_stop && !r.time_status && r.result.cycles<=units && r.result.instructions<=r.result.cycles);
        last=r.result.stop;units-=r.result.cycles;
        if(last!=LQ_STOP_EXIT && last!=LQ_STOP_BUDGET)break;
        if(!r.result.cycles)VERIFY(++stalls<64);
    }
    return unsigned(last);
}
int wmain(int argc,wchar_t** argv)
{
    VERIFY(argc==7);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    const std::wstring kind=argv[4];const bool candidate=!std::wcscmp(argv[5],L"candidate");
    VERIFY(kind==L"fpu" || kind==L"system" || kind==L"fault" || kind==L"lockup");
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(input)),{});VERIFY(!descriptor.empty());
    CheckedCpuSession cpu(argv[1],"cortex-m4f",descriptor,{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected compact-frame MMIO");},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){throw std::runtime_error("unexpected compact-frame MMIO");}});
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    const unsigned offset=kind==L"fpu"?compact_fpu:kind==L"system"?compact_system:compact_fault;
    put32(*flash,0,0x2001f000);put32(*flash,4,0x101+offset);put32(*flash,12,kind==L"lockup"?0:0x301);
    std::memcpy(flash->data()+0x100,compactFramePayload,sizeof(compactFramePayload));put32(*flash,0x300,0x47703601);
    VERIFY(!cpu.start() && !cpu.map(0,flash,5) && !cpu.map(0x20000000,ram,7) && !cpu.reset(LQ_RESET_POWER));
    LqCpuClockState clock{};VERIFY(!cpu.setFrequency(std::wcstoull(argv[3],nullptr,10),clock));
    write32(cpu,0xe000ed98,1);write32(cpu,0xe000ed9c,0x20002000);write32(cpu,0xe000eda0,0x0300001f);
    if(kind==L"fpu")write32(cpu,0xe000ed88,0x00f00000);
    VERIFY(!cpu.setReg(15,0x101+offset));LqCpuCheckedRun ready{};VERIFY(!cpu.run(0,ready) && !ready.time_status);
    if(kind==L"fpu")run(cpu,4);
    const auto originalRam=*ram,originalSections=frameSections(cpu);std::array<uint64_t,17> regs{};
    for(unsigned i=0;i<17;++i)regs[i]=reg(cpu,i==16?25:i);
    LqCpuCheckpointState idle{};VERIFY(!cpu.checkpoint(idle));
    if(candidate)for(unsigned repeat=0;repeat<32;++repeat){
        LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,idle.generation,ram->size(),0,0};
        LqCpuCheckpointState opened{},resolved{};const bool prefix=repeat&1;
        VERIFY(!(prefix?cpu.beginCheckpointPrefix(config,opened):cpu.beginCheckpoint(config,opened)));
        frameRun(cpu,64);
        if(repeat==31)VERIFY(cpu.requestExit());
        LqCpuCheckpointResolution abort{sizeof(abort),0,opened.generation,opened.token,0};
        VERIFY(!cpu.resolveCheckpoint(abort,resolved) && same(idle.own,resolved.own) && *ram==originalRam && cycles(cpu)==idle.current_cycles);
        VERIFY(frameSections(cpu)==originalSections);
        for(unsigned i=0;i<17;++i)VERIFY(reg(cpu,i==16?25:i)==regs[i]);
        if(repeat==31){LqCpuCheckedRun exited{};VERIFY(!cpu.run(0,exited) && !exited.time_status && !exited.result.instructions && exited.result.stop==LQ_STOP_EXIT);}
    }
    const auto stop=frameRun(cpu,64);const auto finalSections=frameSections(cpu);VERIFY(finalSections!=originalSections || *ram!=originalRam);
    if(kind==L"fpu")VERIFY(frameFpu(finalSections)!=frameFpu(originalSections));
    VERIFY(!cpu.clock(clock));std::printf("frameState={\"cycles\":%llu,\"nowPs\":%lld,\"phase\":%llu,\"stop\":%u,\"regs\":[",
        (unsigned long long)cycles(cpu),(long long)clock.now_ps,(unsigned long long)clock.phase,stop);
    for(unsigned i=0;i<17;++i)std::printf("%s%llu",i?",":"",(unsigned long long)reg(cpu,i==16?25:i));std::puts("]}");
    std::ofstream output(std::filesystem::path(argv[6]),std::ios::binary);
    output.write(reinterpret_cast<const char*>(ram->data()),std::streamsize(ram->size()));
    output.write(reinterpret_cast<const char*>(finalSections.data()),std::streamsize(finalSections.size()));output.close();VERIFY(output);
    closeSession(cpu);return 0;
}
