// Two memory planes and a live native prefix; no normal-path rollback/copy.
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../integration/qemu-static/live_block.h"
#include "fixtures/compact_frame_payload.hpp"
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"Live block %d: %s\n",__LINE__,#c);std::exit(1);}}while(0)
int wmain(int argc,wchar_t** argv)
{
    CHECK(argc==8);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    const uint64_t hz=std::wcstoull(argv[3],nullptr,10);const std::wstring mode=argv[4];const bool candidate=!std::wcscmp(argv[5],L"candidate");
    CHECK(mode==L"alu" || mode==L"fpu" || mode==L"mmio" || mode==L"sleep" || mode==L"smc" || mode==L"discard" || mode==L"revision" || mode==L"exit");
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(input)),{});CHECK(!descriptor.empty());
    auto module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);CHECK(module);
    using Lookup=const LqCpuEngineChecked*(*)(const char*,uint32_t);using ClockLookup=const LqCpuClockApi*(*)(const char*,uint32_t);
    auto api=reinterpret_cast<Lookup>(GetProcAddress(module,"lq_cpu_engine_checked"))("tcg-arm",2);
    auto clocks=reinterpret_cast<ClockLookup>(GetProcAddress(module,"lq_cpu_clock_api"))("tcg-arm",1);
    auto live=reinterpret_cast<LqLiveLookup>(GetProcAddress(module,"lq_test_live_block_api"))(1);CHECK(api && clocks && live && live->version==1 && live->struct_size==sizeof(*live));
    auto put=[](auto& bytes,size_t at,uint32_t value){for(unsigned i=0;i<4;++i)bytes[at+i]=uint8_t(value>>(i*8));};
    std::vector<uint8_t> flash(4096),accepted(128*1024);
    put(flash,0,0x2001f000);put(flash,4,0x101);
    const uint8_t loop[]={0,0x20,4,0x49,1,0x30,8,0x60,0xfc,0xe7};std::memcpy(flash.data()+0x100,loop,sizeof(loop));put(flash,0x114,0x20000000);
    if(mode==L"fpu"){
        std::memcpy(flash.data()+0x100,compactFramePayload,sizeof(compactFramePayload));
        const uint8_t enable[]={1,0x48,2,0x49,8,0x60,0xfe,0xe7};std::memcpy(flash.data()+0x600,enable,sizeof(enable));
        put(flash,0x608,0x00f00000);put(flash,0x60c,0xe000ed88);
    }
    if(mode==L"mmio"){put(flash,0x100,0x4902202a);put(flash,0x104,0xe7fe6008);put(flash,0x10c,0x40000000);}
    if(mode==L"sleep"){put(flash,0x100,0x49022001);put(flash,0x104,0xbf306008);put(flash,0x108,0xe7fd);put(flash,0x10c,0x20000000);}
    if(mode==L"smc"){put(flash,0x100,0x49024801);put(flash,0x104,0xe7fe6001);put(flash,0x108,0x20000100);put(flash,0x10c,0x4770272a);put(accepted,0x100,0x47702701);}
    std::vector<uint8_t> privateFlash=flash,privateRam=accepted;
    LqCpu* cpu=nullptr;unsigned mmio=0;LqCpuHost host{};host.opaque=&mmio;
    host.mmio_read=[](void*,uint32_t,unsigned,uint64_t,LqMmioResult*)->uint32_t{CHECK(false);return 0;};
    host.mmio_write=[](void* opaque,uint32_t address,uint32_t value,unsigned size,uint64_t,LqMmioResult* out){CHECK(address==0x40000000 && value==42 && size==4);++*static_cast<unsigned*>(opaque);out->exit=true;};
    LqCpuCreateInfo info{2,"cortex-m4f",descriptor.data(),descriptor.size()};CHECK(!api->create(&info,&host,&cpu) && !api->start(cpu));
    auto* rom=candidate?privateFlash.data():flash.data();auto* ram=candidate?privateRam.data():accepted.data();
    CHECK(!api->map(cpu,0,flash.size(),rom,5) && !api->map(cpu,0x20000000,accepted.size(),ram,7) && !api->map(cpu,0x21000000,accepted.size(),ram,mode==L"smc"?5:3));
    CHECK(!api->map(cpu,0x40000000,4,nullptr,3) && !api->reset(cpu,LQ_RESET_POWER));LqCpuClockState clock{};CHECK(!clocks->set_hz(cpu,hz,&clock));
    LqCpuCheckedRun ready{};CHECK(!api->run(cpu,0,&ready));
    auto regs=[&]{std::array<uint64_t,17> r{};for(unsigned i=0;i<17;++i){unsigned bits=0;CHECK(!api->get_reg(cpu,i==16?25:i,&r[i],&bits) && bits==32);}return r;};
    auto snapshot=[&]{size_t needed=0;int rc=api->save(cpu,nullptr,0,&needed);CHECK((!rc || rc==-ENOSPC) && needed>288);
        std::vector<uint8_t> data(needed);CHECK(!api->save(cpu,data.data(),data.size(),&needed) && needed==data.size());return data;};
    auto edge=[&](uint64_t units){CHECK(!clocks->get(cpu,&clock));const uint64_t ticks=clock.phase+clock.period_num*units;
        return uint64_t(clock.now_ps)+ticks/clock.denominator+(ticks%clock.denominator!=0);};
    if(mode==L"fpu"){
        CHECK(!api->set_reg(cpu,15,0x601));uint64_t done=0;
        for(unsigned retry=0;done<3;++retry){CHECK(retry<64);LqCpuCheckedRun r{};CHECK(!api->run(cpu,1,&r));done+=r.result.cycles;}
        CHECK(!api->set_reg(cpu,15,0x101));
    }
    if(mode==L"smc")CHECK(!api->set_reg(cpu,15,0x21000101) && !api->set_reg(cpu,14,0x101));
    const auto original=accepted;const auto originalSnapshot=snapshot();
    if(candidate){
        LqLiveBinding bindings[]={{0,uint32_t(flash.size()),5,0,flash.data()},{0x20000000,uint32_t(accepted.size()),7,0,accepted.data()},
            {0x21000000,uint32_t(accepted.size()),mode==L"smc"?5u:3u,0,accepted.data()}};
        auto wrong=bindings[0];bindings[0].accepted=privateFlash.data();CHECK(live->bind(cpu,bindings,3,1)==-EINVAL);bindings[0]=wrong;
        CHECK(!live->bind(cpu,bindings,3,1));
    }
    auto step=[&]{LqCpuCheckedRun r{};
        if(candidate){LqLiveReceipt out{};CHECK(!live->execute(cpu,0,1,edge(1),1,sizeof(out),&out) && out.stage==LQ_LIVE_STEP && !out.token && !out.prepare_status);CHECK(out.run_status>=0);r=out.run;}
        else CHECK(!api->run(cpu,1,&r));
        CHECK(r.has_stop && !r.time_status && r.result.cycles<=1);return r;};
    auto normal=[&](uint64_t units){uint64_t done=0;for(unsigned retry=0;done<units;++retry){CHECK(retry<128);auto r=step();done+=r.result.cycles;if(r.result.stop==LQ_STOP_SLEEP)break;}return done;};
    uint64_t done=0;
    if(candidate){
        LqLiveReceipt future{};CHECK(!live->execute(cpu,1,32,edge(0),1,sizeof(future),&future));
        CHECK(future.stage==LQ_LIVE_ACTIVE && future.token && future.end_cycles>=future.start_cycles && future.run_status>=0 && !future.prepare_status);
        CHECK(accepted==original && future.published_bytes==0);
        uint64_t value=0;unsigned bits=0;CHECK(api->get_reg(cpu,0,&value,&bits)==-EBUSY);
        CHECK(api->set_irq(cpu,5,true)==-EBUSY);CHECK(api->close(&cpu)==-EBUSY && cpu);
        size_t needed=0;CHECK(api->save(cpu,nullptr,0,&needed)==-EBUSY);
        const auto futureRam=privateRam;LqLiveReceipt out,prior;std::memset(&out,0xa5,sizeof(out));prior=out;
        CHECK(live->resolve(cpu,future.token,1,0,1,sizeof(out),&out)==-EAGAIN && !std::memcmp(&out,&prior,sizeof(out)));
        const uint64_t acceptedEdge=uint64_t(future.own.now_ps)+(future.own.phase!=0);
        std::thread foreign([&]{CHECK(live->resolve(cpu,future.token,1,acceptedEdge,1,sizeof(out),&out)==-EPERM);});foreign.join();
        if(mode==L"revision")CHECK(live->resolve(cpu,future.token,1,acceptedEdge,2,sizeof(out),&out)==-EXDEV && accepted==original && privateRam==futureRam);
        if(mode==L"exit")CHECK(api->request_exit(cpu));
        const bool abort=mode==L"discard" || mode==L"revision";
        CHECK(!live->resolve(cpu,future.token,!abort,acceptedEdge,1,sizeof(out),&out) && !out.token && out.raw_work==future.raw_work);
        if(abort){CHECK(out.stage==LQ_LIVE_ABORTED && privateRam==original && accepted==original && snapshot()==originalSnapshot);}
        else {CHECK(out.stage==LQ_LIVE_ACCEPTED);CHECK(accepted==futureRam && privateRam==futureRam);done=future.end_cycles-future.start_cycles;}
        CHECK(live->resolve(cpu,future.token,1,acceptedEdge,1,sizeof(out),&out)==-EINVAL);
        if(mode==L"exit"){auto r=step();CHECK(r.result.stop==LQ_STOP_EXIT && !r.result.cycles && !r.result.instructions);}
    }
    if(mode!=L"sleep" || !done)done+=normal(32-done);
    if(!candidate && mode==L"exit"){CHECK(api->request_exit(cpu));LqCpuCheckedRun out{};CHECK(!api->run(cpu,0,&out));}
    if(mode==L"smc"){CHECK(!api->set_reg(cpu,15,0x21000101));normal(1);CHECK(regs()[7]==42);}
    CHECK(mode!=L"mmio" || mmio==1);if(candidate)CHECK(accepted==privateRam);
    uint64_t cycles=0;CHECK(!api->cycles(cpu,&cycles) && !clocks->get(cpu,&clock));auto final=regs();const auto finalSnapshot=snapshot();
    std::ofstream output{std::filesystem::path(argv[7]),std::ios::binary};output.write(reinterpret_cast<const char*>(accepted.data()),accepted.size());
    output.write(reinterpret_cast<const char*>(finalSnapshot.data()),finalSnapshot.size());output.close();CHECK(output);
    for(unsigned retry=0;;++retry){int rc=api->close(&cpu);if(!rc)break;CHECK(retry<1000 && (rc==-EAGAIN || rc==-EBUSY));std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    std::ofstream state{std::filesystem::path(argv[6])};state<<"{\"cycles\":"<<cycles<<",\"nowPs\":"<<clock.now_ps<<",\"phase\":"<<clock.phase<<",\"periodNum\":"<<clock.period_num<<",\"denominator\":"<<clock.denominator<<",\"hz\":"<<clock.frequency_hz<<",\"snapshotBytes\":"<<finalSnapshot.size()<<",\"mmio\":"<<mmio<<",\"regs\":[";
    for(unsigned i=0;i<17;++i)state<<(i?",":"")<<final[i];state<<"]}\n";state.close();CHECK(state);
    std::puts("Live block passed: accepted RAM separated; dirty publication; no commit replay; closed=1");return 0;
}
