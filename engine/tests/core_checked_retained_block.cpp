// Retain a real TCG result, expose origin, then apply without re-execution.
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../integration/qemu-static/retained_block.h"
#include "lqemu/cpu_checkpoint.h"
#include "fixtures/compact_frame_payload.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"Retained block %d: %s\n",__LINE__,#c);std::exit(1);}}while(0)
int wmain(int argc,wchar_t** argv)
{
    CHECK(argc==8);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    const uint64_t hz=std::wcstoull(argv[3],nullptr,10);const std::wstring mode=argv[4];const bool candidate=!std::wcscmp(argv[5],L"candidate");
    CHECK(mode==L"alu" || mode==L"fpu" || mode==L"smc" || mode==L"mmio" || mode==L"ram" || mode==L"code" || mode==L"irq" || mode==L"reset" || mode==L"clock" || mode==L"discard" || mode==L"exit");
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(input)),{});CHECK(!descriptor.empty());
    auto module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);CHECK(module);
    using Lookup=const LqCpuEngineChecked*(*)(const char*,uint32_t);using CpLookup=const LqCpuCheckpointApi*(*)(const char*,uint32_t);using ClockLookup=const LqCpuClockApi*(*)(const char*,uint32_t);
    auto api=reinterpret_cast<Lookup>(GetProcAddress(module,"lq_cpu_engine_checked"))("tcg-arm",2);
    auto cp=reinterpret_cast<CpLookup>(GetProcAddress(module,"lq_cpu_checkpoint_api"))("tcg-arm",2);
    auto clocks=reinterpret_cast<ClockLookup>(GetProcAddress(module,"lq_cpu_clock_api"))("tcg-arm",1);
    auto retained=reinterpret_cast<LqRetainedFunction>(GetProcAddress(module,"lq_test_retained_block"));CHECK(api && cp && clocks && retained);
    LqCpu* cpu=nullptr;unsigned mmio=0;LqCpuHost host{};host.opaque=&mmio;
    host.mmio_read=[](void*,uint32_t,unsigned,uint64_t,LqMmioResult*)->uint32_t{CHECK(false);return 0;};
    host.mmio_write=[](void* opaque,uint32_t address,uint32_t value,unsigned size,uint64_t,LqMmioResult* out){CHECK(address==0x40000000 && value==42 && size==4);++*static_cast<unsigned*>(opaque);out->exit=true;};
    LqCpuCreateInfo info{2,"cortex-m4f",descriptor.data(),descriptor.size()};CHECK(!api->create(&info,&host,&cpu) && !api->start(cpu));
    std::vector<uint8_t> flash(4096),ram(128*1024);auto put=[](auto& data,size_t at,uint32_t value){for(unsigned i=0;i<4;++i)data[at+i]=uint8_t(value>>(i*8));};
    put(flash,0,0x2001f000);put(flash,4,0x101);
    const uint8_t loop[]={0,0x20,4,0x49,1,0x30,8,0x60,0xfc,0xe7};std::memcpy(flash.data()+0x100,loop,sizeof(loop));put(flash,0x114,0x20000000);
    if(mode==L"fpu")std::memcpy(flash.data()+0x100,compactFramePayload,sizeof(compactFramePayload));
    if(mode==L"mmio"){put(flash,0x100,0x4902202a);put(flash,0x104,0xe7fe6008);put(flash,0x10c,0x40000000);}
    if(mode==L"smc"){put(flash,0x100,0x49024801);put(flash,0x104,0xe7fe6001);put(flash,0x108,0x20000100);put(flash,0x10c,0x4770272a);put(ram,0x100,0x47702701);}
    CHECK(!api->map(cpu,0,flash.size(),flash.data(),5) && !api->map(cpu,0x20000000,ram.size(),ram.data(),7) && !api->map(cpu,0x21000000,ram.size(),ram.data(),mode==L"smc"?5:3));
    CHECK(!api->map(cpu,0x40000000,4,nullptr,3) && !api->reset(cpu,LQ_RESET_POWER));LqCpuClockState clock{};CHECK(!clocks->set_hz(cpu,hz,&clock));
    LqCpuCheckedRun ready{};CHECK(!api->run(cpu,0,&ready));
    auto regs=[&]{std::array<uint64_t,17> r{};for(unsigned i=0;i<17;++i){unsigned bits=0;CHECK(!api->get_reg(cpu,i==16?25:i,&r[i],&bits) && bits==32);}return r;};
    auto run=[&](uint64_t count,bool blocked){for(unsigned retry=0;count;++retry){CHECK(retry<64);LqCpuCheckedRun r{};
        CHECK(!api->run(cpu,count,&r) && r.has_stop && !r.time_status && r.result.cycles<=count);count-=r.result.cycles;
        if(blocked){LqCpuCheckpointState state{};CHECK(!cp->query(cpu,&state));if(state.flags&LQ_CPU_CHECKPOINT_MMIO_BLOCKED)break;}}};
    if(mode==L"fpu"){
        uint8_t enable[]={1,0x48,2,0x49,8,0x60,0xfe,0xe7};uint32_t literals[2]={0x00f00000,0xe000ed88};
        CHECK(!api->debug_access(cpu,0x600,enable,sizeof(enable),true) && !api->debug_access(cpu,0x608,literals,sizeof(literals),true) && !api->set_reg(cpu,15,0x601));
        run(3,false);CHECK(!api->set_reg(cpu,15,0x101));
    }
    if(mode==L"smc")CHECK(!api->set_reg(cpu,15,0x21000101) && !api->set_reg(cpu,14,0x101));
    auto snapshot=[&]{size_t needed=0;int rc=api->save(cpu,nullptr,0,&needed);CHECK((!rc || rc==-ENOSPC) && needed>288);
        std::vector<uint8_t> data(needed);CHECK(!api->save(cpu,data.data(),data.size(),&needed) && needed==data.size());return data;};
    const auto originalRam=ram;const auto originalRegs=regs();CHECK(!clocks->get(cpu,&clock));const auto originalClock=clock;
    const auto originalSnapshot=snapshot();
    LqRetainedReceipt capsule{};bool changed=mode==L"ram" || mode==L"code" || mode==L"irq" || mode==L"reset" || mode==L"clock";
    if(candidate){
        LqCpuCheckpointState idle{},opened{},current{};CHECK(!cp->query(cpu,&idle));
        LqCpuCheckpointConfig c{sizeof(c),LQ_CPU_CHECKPOINT_EXPERIMENTAL,idle.generation,1024*1024,0,0};CHECK(!cp->begin(cpu,&c,&opened));
        run(32,mode==L"mmio");CHECK(!cp->query(cpu,&current) && !mmio);
        const auto futureRam=ram;const auto futureRegs=regs();
        CHECK(!retained(cpu,LQ_RETAIN_SEAL,opened.token,0,sizeof(capsule),&capsule));
        CHECK(capsule.token && capsule.end_cycles==current.current_cycles && capsule.start_cycles==idle.current_cycles);
        CHECK(ram==originalRam && regs()==originalRegs && !clocks->get(cpu,&clock) && !std::memcmp(&clock,&originalClock,sizeof(clock)));
        CHECK(snapshot()==originalSnapshot);
        CHECK(api->close(&cpu)==-EBUSY && cpu);
        LqRetainedReceipt out,prior;std::memset(&out,0xa5,sizeof(out));prior=out;
        CHECK(retained(cpu,LQ_RETAIN_APPLY,capsule.token,0,sizeof(out),&out)==-EAGAIN && !std::memcmp(&out,&prior,sizeof(out)));
        std::thread foreign([&]{CHECK(retained(cpu,LQ_RETAIN_APPLY,capsule.token,UINT64_MAX,sizeof(out),&out)==-EPERM && !std::memcmp(&out,&prior,sizeof(out)));});foreign.join();
        if(mode==L"ram")ram.back()=0x55;
        if(mode==L"code")flash.back()=0x55;
        if(mode==L"irq")CHECK(!api->set_irq(cpu,5,true));
        if(mode==L"reset")CHECK(!api->reset(cpu,LQ_RESET_POWER));
        if(mode==L"clock")CHECK(!clocks->set_hz(cpu,hz==16000000?12000000:16000000,&clock));
        if(mode==L"exit")CHECK(api->request_exit(cpu));
        if(mode==L"smc"){
            // Prime a TB for OLD bytes through the read-only executable alias
            // after SEAL. A second read-only checkpoint restores the complete
            // origin without invalidating this newly translated code page.
            LqCpuCheckpointState idle2{},open2{},closed2{};CHECK(!cp->query(cpu,&idle2));
            LqCpuCheckpointConfig c2{sizeof(c2),LQ_CPU_CHECKPOINT_EXPERIMENTAL,idle2.generation,1024*1024,0,0};
            CHECK(!cp->begin(cpu,&c2,&open2));run(1,false);
            LqCpuCheckpointResolution abort2{sizeof(abort2),0,open2.generation,open2.token,0};
            CHECK(!cp->resolve(cpu,&abort2,&closed2) && snapshot()==originalSnapshot && ram==originalRam);
        }
        const uint64_t edge=uint64_t(capsule.own.now_ps)+(capsule.own.phase!=0);
        if(changed){
            const auto beforeRam=ram;const auto beforeRegs=regs();CHECK(retained(cpu,LQ_RETAIN_APPLY,capsule.token,edge,sizeof(out),&out)==-EXDEV);
            CHECK(ram==beforeRam && regs()==beforeRegs && !std::memcmp(&out,&prior,sizeof(out)));
        }
        if(changed || mode==L"discard")CHECK(!retained(cpu,LQ_RETAIN_DISCARD,capsule.token,0,sizeof(out),&out));
        else{
            CHECK(!retained(cpu,LQ_RETAIN_APPLY,capsule.token,edge,sizeof(out),&out));CHECK(ram==futureRam && regs()==futureRegs && !mmio && (mode==L"smc" || out.raw_work==capsule.raw_work));
            CHECK(!clocks->get(cpu,&clock) && !std::memcmp(&clock,&capsule.own,sizeof(clock)));
            if(mode==L"exit"){LqCpuCheckedRun r{};CHECK(!api->run(cpu,0,&r) && r.result.stop==LQ_STOP_EXIT && !r.result.instructions);}
        }
        CHECK(!out.token);CHECK(retained(cpu,LQ_RETAIN_APPLY,capsule.token,edge,sizeof(out),&out)==-EINVAL);
    }else if(!changed && mode!=L"discard")run(mode==L"mmio"?2:32,false);
    if(mode==L"smc"){CHECK(!api->set_reg(cpu,15,0x21000101));run(1,false);CHECK(regs()[7]==42);}
    if(mode==L"mmio")for(unsigned retry=0;!mmio;++retry){CHECK(retry<16);LqCpuCheckedRun r{};CHECK(!api->run(cpu,1,&r));}
    CHECK(mode!=L"mmio" || mmio==1);
    uint64_t cycles=0;CHECK(!api->cycles(cpu,&cycles) && !clocks->get(cpu,&clock));auto final=regs();
    const auto finalSnapshot=snapshot();
    std::ofstream output{std::filesystem::path(argv[7]),std::ios::binary};output.write(reinterpret_cast<const char*>(ram.data()),ram.size());
    output.write(reinterpret_cast<const char*>(finalSnapshot.data()),finalSnapshot.size());output.close();CHECK(output);
    for(unsigned retry=0;;++retry){int rc=api->close(&cpu);if(!rc)break;CHECK(retry<1000 && (rc==-EAGAIN || rc==-EBUSY));std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    std::ofstream state{std::filesystem::path(argv[6])};state<<"{\"cycles\":"<<cycles<<",\"nowPs\":"<<clock.now_ps<<",\"phase\":"<<clock.phase<<",\"periodNum\":"<<clock.period_num<<",\"denominator\":"<<clock.denominator<<",\"hz\":"<<clock.frequency_hz<<",\"snapshotBytes\":"<<finalSnapshot.size()<<",\"mmio\":"<<mmio<<",\"regs\":[";
    for(unsigned i=0;i<17;++i)state<<(i?",":"")<<final[i];state<<"]}\n";state.close();CHECK(state);
    std::puts("Retained block passed: accepted origin exposed; forward result applied without guest replay; closed=1");return 0;
}
