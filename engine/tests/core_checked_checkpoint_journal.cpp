// First-write coverage: warm/cold TLB, overlapping aliases and split stores.
// SPDX-License-Identifier: GPL-3.0-or-later
#define wmain previous_checkpoint_wmain
#include "core_checked_checkpoint_api.cpp"
#undef wmain
#include <array>
int wmain(int argc,wchar_t** argv)
{
    VERIFY(argc==7);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    const std::wstring kind=argv[4];const bool candidate=!std::wcscmp(argv[5],L"candidate");
    VERIFY(kind==L"warm" || kind==L"cold" || kind==L"overlap" || kind==L"cross" || kind==L"unaligned-host" || kind==L"victim" || kind==L"helper-tail");
    const bool tail=kind==L"helper-tail",guarded=kind==L"unaligned-host" || tail;
    const size_t guard=guarded?17:0,bytes=128*1024+(tail?513:0);
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(input)),{});VERIFY(!descriptor.empty());
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(bytes+2*guard,0xa5);
    auto* host=ram->data()+guard;std::fill(host,host+bytes,0);
    put32(*flash,0,0x2001f000);put32(*flash,4,0x101);
    const uint8_t code[]={0x3f,0x49,0x08,0x68,0x01,0x30,0x08,0x60,0x3e,0x49,0x08,0x68,0x03,0x30,0x08,0x60,0xf6,0xe7};
    std::memcpy(flash->data()+0x100,code,sizeof(code));
    const uint32_t first=kind==L"overlap"?0x21000000:0x20000000+(kind==L"cross"?1022:0);
    const uint32_t second=kind==L"victim"?0x21000000:kind==L"overlap"?0x210003fc:0x20000000+(kind==L"cross"?2046:1020);
    put32(*flash,0x200,first);put32(*flash,0x204,second);
    CheckedCpuSession s(argv[1],"cortex-m4f",descriptor,{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected journal MMIO");},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){throw std::runtime_error("unexpected journal MMIO");}});
    VERIFY(!s.start() && !s.map(0,flash,5) && !s.mapStorage(0x20000000,bytes,host,ram,3));
    if(kind==L"overlap")VERIFY(!s.mapStorage(0x21000000,2048,host+512,ram,3));
    if(kind==L"victim")VERIFY(!s.mapStorage(0x21000000,bytes,host,ram,3));
    if(tail)VERIFY(!s.mapMmio(0x40000000,4096,3));
    VERIFY(!s.reset(LQ_RESET_POWER));LqCpuClockState clock{};const uint64_t hz=std::wcstoull(argv[3],nullptr,10);
    VERIFY(!s.setFrequency(hz,clock));run(s,9,1);
    // A reset evicts the TLB but preserves RAM and its ordinary dirty bits.
    // The cold case therefore needs the new-fill hook, not just begin's walk.
    if(kind==L"cold"){
        VERIFY(!s.reset(LQ_RESET_POWER) && !s.setFrequency(hz,clock));
        LqCpuCheckedRun ready{};VERIFY(!s.run(0,ready) && !ready.time_status);
    }
    if(tail){
        write32(s,0xe000e100,1u<<5);write32(s,0xe000ed08,0x40000000);
        VERIFY(!s.setReg(15,0x101) && !s.setReg(13,(0x20000000+bytes)&~7u) && !s.setIrq(5,true));
    }
    const auto original=*ram;LqCpuCheckpointState before{};VERIFY(!s.checkpoint(before));
    std::array<uint64_t,17> registers{};for(unsigned i=0;i<17;++i)registers[i]=reg(s,i==16?25:i);
    if(candidate){
        // Repeated commit/abort cycles must rearm the same warm TLB entries.
        // Commit zero work is intentional: no reference state is advanced.
        for(unsigned repeat=0;repeat<32;++repeat){
            LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,before.generation,256*1024,0,0};
            LqCpuCheckpointState opened{},resolved{};VERIFY(!s.beginCheckpoint(config,opened));
            const bool commit=repeat%4==3;
            if(!commit){
                if(tail){
                    LqCpuCheckpointState preview{};
                    for(unsigned retry=0;retry<64;++retry){
                        LqCpuCheckedRun blocked{};VERIFY(!s.run(64,blocked) && !blocked.time_status && !s.checkpoint(preview));
                        if(preview.flags&LQ_CPU_CHECKPOINT_MMIO_BLOCKED)break;VERIFY(retry<63);
                    }
                }else run(s,64);
                VERIFY(*ram!=original);
            }
            LqCpuCheckpointResolution resolution{sizeof(resolution),commit?1u:0u,opened.generation,opened.token,0};
            VERIFY(!s.resolveCheckpoint(resolution,resolved));
            VERIFY(*ram==original && same(before.own,resolved.own));
            for(unsigned i=0;i<17;++i)VERIFY(reg(s,i==16?25:i)==registers[i]);
        }
    }
    if(!tail)run(s,64,1);
    for(size_t i=0;i<guard;++i)VERIFY((*ram)[i]==0xa5 && (*ram)[ram->size()-1-i]==0xa5);
    VERIFY(!s.clock(clock));std::printf("journalState={\"cycles\":%llu,\"nowPs\":%lld,\"phase\":%llu,\"regs\":[",
        (unsigned long long)cycles(s),(long long)clock.now_ps,(unsigned long long)clock.phase);
    for(unsigned i=0;i<17;++i)std::printf("%s%llu",i?",":"",(unsigned long long)reg(s,i==16?25:i));std::puts("]}");
    std::ofstream output(std::filesystem::path(argv[6]),std::ios::binary);
    output.write(reinterpret_cast<const char*>(ram->data()),std::streamsize(ram->size()));output.close();VERIFY(output);
    if(tail)VERIFY(!s.setIrq(5,false) && !s.reset(LQ_RESET_POWER));
    closeSession(s);return 0;
}
