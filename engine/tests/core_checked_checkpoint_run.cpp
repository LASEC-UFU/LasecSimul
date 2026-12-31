// Private aggregate ABI exercise; linked to the complete Main graph.
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../integration/qemu-static/checkpoint_run_receipt.h"
#include "lqemu/cpu_clock.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <iterator>
#include <thread>
#include <vector>
#define REQUIRE(c) do{if(!(c)){std::fprintf(stderr,"Checkpoint run %d: %s\n",__LINE__,#c);std::exit(1);}}while(0)
int wmain(int argc,wchar_t** argv)
{
    REQUIRE(argc==9);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    const uint64_t hz=std::wcstoull(argv[3],nullptr,10);const std::wstring mode=argv[4];const bool aggregate=!std::wcscmp(argv[5],L"aggregate");
    const bool fault=mode==L"run-error" || mode==L"sample-error";
    REQUIRE(mode==L"commit" || mode==L"abort" || mode==L"prefix" || mode==L"mmio" || fault);
    const uint64_t blocks=std::wcstoull(argv[6],nullptr,10);REQUIRE(blocks>=1 && blocks<=8192);
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(input)),{});REQUIRE(!descriptor.empty());
    auto module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);REQUIRE(module);
    using Lookup=const LqCpuEngineChecked*(*)(const char*,uint32_t);using CheckpointLookup=const LqCpuCheckpointApi*(*)(const char*,uint32_t);
    using ClockLookup=const LqCpuClockApi*(*)(const char*,uint32_t);
    auto api=reinterpret_cast<Lookup>(GetProcAddress(module,"lq_cpu_engine_checked"))("tcg-arm",2);
    auto cp=reinterpret_cast<CheckpointLookup>(GetProcAddress(module,"lq_cpu_checkpoint_api"))("tcg-arm",1);
    auto clockApi=reinterpret_cast<ClockLookup>(GetProcAddress(module,"lq_cpu_clock_api"))("tcg-arm",1);
    auto combined=reinterpret_cast<LqTestCheckpointRunFunction>(GetProcAddress(module,"lq_test_checkpoint_run"));REQUIRE(api && cp && clockApi && combined);
    LqCpu* cpu=nullptr;unsigned mmio=0;
    struct Host {unsigned* count;LqTestCheckpointRunFunction fn;LqCpu** cpu;};Host context{&mmio,combined,&cpu};
    LqCpuHost host{};host.opaque=&context;
    host.mmio_read=[](void*,uint32_t,unsigned,uint64_t,LqMmioResult*)->uint32_t{REQUIRE(false);return 0;};
    host.mmio_write=[](void* opaque,uint32_t address,uint32_t,unsigned size,uint64_t,LqMmioResult* result){
        auto& c=*static_cast<Host*>(opaque);REQUIRE(address==0x40000000 && size==4);++*c.count;result->exit=true;
        LqTestCheckpointRunReceipt out,before;std::memset(&out,0xa5,sizeof(out));before=out;
        LqCpuCheckpointConfig config{};REQUIRE(c.fn(*c.cpu,&config,16,0,sizeof(out),&out)<0 && !std::memcmp(&out,&before,sizeof(out)));
    };
    LqCpuCreateInfo info{2,"cortex-m4f",descriptor.data(),descriptor.size()};REQUIRE(!api->create(&info,&host,&cpu) && !api->start(cpu));
    std::vector<uint8_t> flash(4096),ram(128*1024);auto put=[](auto& bytes,size_t at,uint32_t value){for(unsigned i=0;i<4;++i)bytes[at+i]=uint8_t(value>>(i*8));};
    put(flash,0,0x2001f000);put(flash,4,0x101);
    const uint8_t loop[]={0,0x20,4,0x49,1,0x30,8,0x60,0xfc,0xe7};std::memcpy(flash.data()+0x100,loop,sizeof(loop));put(flash,0x114,0x20000000);
    if(mode==L"mmio"){put(flash,0x100,0x4902202a);put(flash,0x104,0x30016008);put(flash,0x108,0xe7fe6048);put(flash,0x10c,0x40000000);}
    REQUIRE(!api->map(cpu,0,flash.size(),flash.data(),5) && !api->map(cpu,0x20000000,ram.size(),ram.data(),7) && !api->map(cpu,0x40000000,8,nullptr,3) && !api->reset(cpu,LQ_RESET_POWER));
    LqCpuClockState clock{};REQUIRE(!clockApi->set_hz(cpu,hz,&clock));LqCpuCheckedRun ready{};REQUIRE(!api->run(cpu,0,&ready));
    LqCpuCheckpointState idle{};REQUIRE(!cp->query(cpu,&idle));
    LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,idle.generation,ram.size(),0,0};
    auto refuse=[&](const LqCpuCheckpointConfig* c,uint64_t budget,uint32_t prefix,uint32_t size,LqTestCheckpointRunReceipt* output){
        const auto beforeRam=ram;LqTestCheckpointRunReceipt before{};if(output)before=*output;uint64_t old=0,after=0;REQUIRE(!api->cycles(cpu,&old));
        REQUIRE(combined(cpu,c,budget,prefix,size,output)<0 && (!output || !std::memcmp(output,&before,sizeof(before))) && !api->cycles(cpu,&after) && old==after && ram==beforeRam);
    };
    LqTestCheckpointRunReceipt refused;std::memset(&refused,0xa5,sizeof(refused));
    refuse(nullptr,16,0,sizeof(refused),&refused);refuse(&config,0,0,sizeof(refused),&refused);refuse(&config,16,2,sizeof(refused),&refused);
    refuse(&config,16,0,sizeof(refused)-1,&refused);refuse(&config,16,0,sizeof(refused),nullptr);
    auto invalid=config;++invalid.generation;refuse(&invalid,16,0,sizeof(refused),&refused);invalid=config;invalid.memory_limit=1;refuse(&invalid,16,0,sizeof(refused),&refused);
    std::thread foreign([&]{const auto before=refused;
        REQUIRE(combined(cpu,&config,16,0,sizeof(refused),&refused)==-EPERM && !std::memcmp(&before,&refused,sizeof(before)));});
    foreign.join();
    auto sample=[&](LqTestCheckpointRunReceipt& r){
        REQUIRE(!cp->query(cpu,&r.current));for(unsigned i=0;i<17;++i){uint64_t value=0;unsigned bits=0;REQUIRE(!api->get_reg(cpu,i==16?25:i,&value,&bits) && bits==32);
            if(i==16)r.xpsr=uint32_t(value);else r.regs[i]=uint32_t(value);}
    };
    auto block=[&](bool verify){
        LqTestCheckpointRunReceipt receipt{};const bool prefix=mode==L"prefix";const auto beforeRam=verify?ram:std::vector<uint8_t>{};
        if(aggregate)REQUIRE(!combined(cpu,&config,16,prefix,sizeof(receipt),&receipt));
        else{
            auto table=prefix?reinterpret_cast<CheckpointLookup>(GetProcAddress(module,"lq_cpu_checkpoint_api"))("tcg-arm",2):cp;
            REQUIRE(table && !table->begin(cpu,&config,&receipt.opened));receipt.run_status=api->run(cpu,16,&receipt.run);sample(receipt);receipt.stage=3;receipt.version=1;receipt.struct_size=sizeof(receipt);
        }
        if(!fault)REQUIRE(receipt.stage==3 && receipt.version==1 && receipt.struct_size==sizeof(receipt) && !receipt.reserved && !receipt.sample_status && !receipt.run_status && receipt.run.has_stop && !receipt.run.time_status);
        else{
            REQUIRE(aggregate && receipt.version==1 && receipt.opened.token);
            if(mode==L"run-error")REQUIRE(receipt.run_status==-EIO && !receipt.sample_status && receipt.stage==3);
            else REQUIRE(!receipt.run_status && receipt.sample_status==-EIO && receipt.stage==2);
        }
        REQUIRE(receipt.opened.token && receipt.current.token==receipt.opened.token && receipt.current.current_cycles==receipt.opened.start_cycles+receipt.run.result.cycles);
        if(mode==L"mmio")for(unsigned retry=0;!(receipt.current.flags&LQ_CPU_CHECKPOINT_MMIO_BLOCKED);++retry){
            REQUIRE(retry<16 && receipt.run.result.stop==LQ_STOP_EXIT && !receipt.run.result.cycles);
            REQUIRE(!api->run(cpu,16,&receipt.run));sample(receipt);
        }
        if(verify && !fault){auto actual=receipt;sample(actual);REQUIRE(!std::memcmp(actual.regs,receipt.regs,sizeof(actual.regs)) && actual.xpsr==receipt.xpsr);
            REQUIRE(!std::memcmp(&actual.current,&receipt.current,sizeof(actual.current)));
            refuse(&config,16,0,sizeof(refused),&refused);}
        if(mode==L"mmio")REQUIRE(!mmio && (receipt.current.flags&LQ_CPU_CHECKPOINT_MMIO_BLOCKED));
        LqCpuCheckpointResolution resolution{sizeof(resolution),uint32_t(mode==L"commit" || mode==L"prefix"),receipt.opened.generation,receipt.opened.token,0};LqCpuCheckpointState resolved{};
        const auto rc=cp->resolve(cpu,&resolution,&resolved);REQUIRE(!rc && !resolved.token);
        if(!resolution.commit && verify)REQUIRE(ram==beforeRam && resolved.current_cycles==receipt.opened.start_cycles);
    };
    if(mode!=L"mmio")for(unsigned i=0;i<64;++i)block(true);
    const auto affinity=SetThreadAffinityMask(GetCurrentThread(),DWORD_PTR(1)<<4);REQUIRE(affinity);
    const auto start=std::chrono::steady_clock::now();for(uint64_t i=0;i<blocks;++i)block(false);
    const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();REQUIRE(SetThreadAffinityMask(GetCurrentThread(),affinity));
    if(mode==L"mmio")for(unsigned retry=0;!mmio;++retry){LqCpuCheckedRun r{};REQUIRE(retry<16 && !api->run(cpu,3,&r));}REQUIRE(mode!=L"mmio" || mmio==1);
    uint64_t cycles=0;REQUIRE(!api->cycles(cpu,&cycles) && !clockApi->get(cpu,&clock));std::array<uint64_t,17> regs{};
    for(unsigned i=0;i<17;++i){unsigned bits=0;REQUIRE(!api->get_reg(cpu,i==16?25:i,&regs[i],&bits) && bits==32);}
    std::ofstream output(std::filesystem::path(argv[8]),std::ios::binary);output.write(reinterpret_cast<const char*>(ram.data()),ram.size());output.close();REQUIRE(output);
    for(unsigned retry=0;;++retry){int rc=api->close(&cpu);if(!rc)break;REQUIRE(retry<1000 && (rc==-EBUSY || rc==-EAGAIN));std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    std::ofstream state{std::filesystem::path(argv[7])};state<<"{\"cycles\":"<<cycles<<",\"nowPs\":"<<clock.now_ps<<",\"phase\":"<<clock.phase<<",\"wallNs\":"<<ns<<",\"blocks\":"<<blocks<<",\"mmio\":"<<mmio<<",\"regs\":[";
    for(unsigned i=0;i<17;++i)state<<(i?",":"")<<regs[i];state<<"]}\n";state.close();REQUIRE(state);
    std::puts("Checkpoint aggregate receipt passed: separate queries equal; closed=1 affinityRestored=1");return 0;
}
