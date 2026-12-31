// Restored code must invalidate every executable backing alias.
// SPDX-License-Identifier: GPL-3.0-or-later
#define wmain previous_checkpoint_wmain
#include "core_checked_checkpoint_api.cpp"
#undef wmain
int wmain(int argc,wchar_t** argv)
{
    VERIFY(argc==5 || argc==6);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    const unsigned codeOffset=argc==6?std::wcstoul(argv[5],nullptr,0):0x400;
    VERIFY(codeOffset==0x400 || codeOffset==0x3fe);
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(input)),{});VERIFY(!descriptor.empty());
    CheckedCpuSession s(argv[1],"cortex-m4f",descriptor,{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected code-test MMIO");},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){throw std::runtime_error("unexpected code-test MMIO");}});
    VERIFY(!s.start() && s.supportsCheckpoint());
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    put32(*flash,0,0x2001f000);put32(*flash,4,0x101);
    auto op=[&](unsigned at,uint16_t value){(*flash)[at]=uint8_t(value);(*flash)[at+1]=uint8_t(value>>8);};
    // Prime a RAM TB through its primary executable mapping.
    op(0x100,0x4c1f);op(0x102,0x47a0);op(0x104,0xbf00);op(0x106,0xe7fc);
    put32(*flash,0x180,0x20000001+codeOffset);put32(*ram,codeOffset,0x47702505); // movs r5,#5; bx lr
    // Modify through a distinct writable alias, then translate/execute the
    // new bytes through the immutable alias during the private checkpoint.
    op(0x140,0x4810);op(0x142,0x4911);op(0x144,0x6001);op(0x146,0x4c11);op(0x148,0x47a0);op(0x14a,0xe7fe);
    put32(*flash,0x184,0x21000000+codeOffset);put32(*flash,0x188,0x47702507);put32(*flash,0x18c,0x22000001+codeOffset);
    VERIFY(!s.map(0,flash,5) && !s.map(0x20000000,ram,7) && !s.map(0x21000000,ram,7) && !s.map(0x22000000,ram,5));
    VERIFY(!s.reset(LQ_RESET_POWER));LqCpuClockState clock{};
    VERIFY(!s.setFrequency(std::wcstoull(argv[3],nullptr,10),clock));run(s,4,1);VERIFY(reg(s,5)==5);
    VERIFY(!s.setReg(15,0x141));const auto originalRam=*ram;
    LqCpuCheckpointState idle{},opened{},resolved{};VERIFY(!s.checkpoint(idle));
    LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,idle.generation,1024*1024,0,0};
    VERIFY(!s.beginCheckpoint(config,opened));run(s,32);
    VERIFY(reg(s,5)==7 && (*ram)[codeOffset]==7);
    VERIFY(s.requestExit());LqCpuCheckpointResolution resolution{sizeof(resolution),0,opened.generation,opened.token,0};
    VERIFY(!s.resolveCheckpoint(resolution,resolved) && *ram==originalRam && reg(s,5)==5 && same(idle.own,resolved.own));
    // Re-executing exactly the previously translated alias must read the
    // restored #5 instruction, even though that alias itself had no RAM copy.
    // A tiny allowance may select a fresh count-limited TB and hide stale
    // generic translations. Match the ordinary multi-instruction path and
    // return to a loop that cannot overwrite R5 with another alias's result.
    VERIFY(!s.setReg(15,0x22000001+codeOffset) && !s.setReg(14,0x14b));run(s,16);
    VERIFY(reg(s,5)==5 && *ram==originalRam);
    std::printf("codeCheckpointState={\"cycles\":%llu,\"r5\":%llu,\"pc\":%llu,\"codeOffset\":%u,\"fullRamRestored\":true,\"readOnlyAlias\":true}\n",
        (unsigned long long)cycles(s),(unsigned long long)reg(s,5),(unsigned long long)reg(s,15),codeOffset);
    std::ofstream output(std::filesystem::path(argv[4]),std::ios::binary);
    output.write(reinterpret_cast<const char*>(ram->data()),std::streamsize(ram->size()));output.close();VERIFY(output);
    closeSession(s);return 0;
}
