// Late Scheduler inputs: materialize the preceding prefix BEFORE mutation.
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../integration/qemu-static/live_ingress.h"
#include "simulation/Scheduler.hpp"
#include "lqemu/time.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>
using lasecsimul::simulation::Scheduler;
using lasecsimul::simulation::LockstepSync;
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"Live ingress %d: %s\n",__LINE__,#c);std::exit(1);}}while(0)
int wmain(int argc,wchar_t** argv)
{
    CHECK(argc==9);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    const uint64_t hz=std::wcstoull(argv[3],nullptr,10);const std::wstring kind=argv[4],timing=argv[5];const bool candidate=!std::wcscmp(argv[6],L"candidate");
    CHECK(kind==L"dma" || kind==L"irq" || kind==L"observe");CHECK(timing==L"early" || timing==L"between" || timing==L"tie" || timing==L"origin");
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(input)),{});CHECK(!descriptor.empty());
    auto module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);CHECK(module);
    using Lookup=const LqCpuEngineChecked*(*)(const char*,uint32_t);using ClockLookup=const LqCpuClockApi*(*)(const char*,uint32_t);
    auto api=reinterpret_cast<Lookup>(GetProcAddress(module,"lq_cpu_engine_checked"))("tcg-arm",2);
    auto clocks=reinterpret_cast<ClockLookup>(GetProcAddress(module,"lq_cpu_clock_api"))("tcg-arm",1);
    auto live=reinterpret_cast<LqLiveLookup>(GetProcAddress(module,"lq_test_live_block_api"))(1);
    auto ingress=reinterpret_cast<LqLiveIngressLookup>(GetProcAddress(module,"lq_test_live_ingress_api"))(1);
    CHECK(api && clocks && live && ingress && ingress->version==1 && ingress->struct_size==sizeof(*ingress));
    auto put=[](auto& data,size_t at,uint32_t value){for(unsigned i=0;i<4;++i)data[at+i]=uint8_t(value>>(i*8));};
    std::vector<uint8_t> flash(4096),accepted(128*1024);put(flash,0,0x2001f000);put(flash,4,0x101);put(flash,84,0x201);
    const uint8_t loop[]={0,0x20,4,0x49,0x0b,0x6c,1,0x30,0xc0,0x18,8,0x60,0xfa,0xe7};
    std::memcpy(flash.data()+0x100,loop,sizeof(loop));put(flash,0x114,0x20000000);
    const uint8_t irq[]={1,0x37,2,0x4a,0x97,0x60,0x70,0x47};std::memcpy(flash.data()+0x200,irq,sizeof(irq));put(flash,0x20c,0x20000000);
    const uint8_t enable[]={1,0x48,2,0x49,8,0x60,0xfe,0xe7};std::memcpy(flash.data()+0x600,enable,sizeof(enable));put(flash,0x608,1u<<5);put(flash,0x60c,0xe000e100);
    auto privateFlash=flash,privateRam=accepted;
    LqCpu *cpu=nullptr;LqCpuHost host{};
    host.mmio_read=[](void*,uint32_t,unsigned,uint64_t,LqMmioResult*)->uint32_t{CHECK(false);return 0;};
    host.mmio_write=[](void*,uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult*){CHECK(false);};
    LqCpuCreateInfo info{2,"cortex-m4f",descriptor.data(),descriptor.size()};CHECK(!api->create(&info,&host,&cpu) && !api->start(cpu));
    CHECK(!api->map(cpu,0,flash.size(),candidate?privateFlash.data():flash.data(),5) &&
        !api->map(cpu,0x20000000,accepted.size(),candidate?privateRam.data():accepted.data(),7) &&
        !api->map(cpu,0x21000000,accepted.size(),candidate?privateRam.data():accepted.data(),3) && !api->reset(cpu,LQ_RESET_POWER));
    LqCpuClockState clock{};CHECK(!clocks->set_hz(cpu,hz,&clock));
    LqCpuCheckedRun ready{};CHECK(!api->run(cpu,0,&ready) && !api->set_reg(cpu,15,0x601));
    for(unsigned retries=0,done=0;done<3;++retries){CHECK(retries<64);LqCpuCheckedRun r{};CHECK(!api->run(cpu,1,&r));done+=unsigned(r.result.cycles);}
    CHECK(!api->set_reg(cpu,15,0x101) && !clocks->get(cpu,&clock));uint64_t startCycles=0;CHECK(!api->cycles(cpu,&startCycles) && startCycles==3);
    LqClock initial{clock.now_ps,clock.denominator,clock.phase,clock.period_num};
    auto edge=[&](uint64_t units){LqTime ps=0;CHECK(lq_clock_edge(&initial,units,&ps));return uint64_t(ps)/1000+(ps%1000!=0);};
    Scheduler* active=nullptr;Scheduler scheduler(1,[&]{active->dirtySet().clear();return false;});active=&scheduler;
    scheduler.runUntil(edge(0));uint64_t revision=1,done=0,version=0;unsigned inputs=0,observers=0;bool cleared=false;
    if(candidate){LqLiveBinding bindings[]={{0,uint32_t(flash.size()),5,0,flash.data()},
        {0x20000000,uint32_t(accepted.size()),7,0,accepted.data()},{0x21000000,uint32_t(accepted.size()),3,0,accepted.data()}};
        CHECK(!live->bind(cpu,bindings,3,revision));}
    std::ofstream trace{std::filesystem::path(argv[7]),std::ios::binary};CHECK(trace);
    auto record=[&](uint64_t value){trace.write(reinterpret_cast<const char*>(&value),sizeof(value));CHECK(trace);};
    auto snapshot=[&](uint64_t tag){
        record(tag);record(scheduler.nowNs());uint64_t cycles=0;CHECK(!api->cycles(cpu,&cycles));record(cycles);
        CHECK(!clocks->get(cpu,&clock));record(uint64_t(clock.now_ps));record(clock.phase);record(clock.period_num);record(clock.denominator);
        for(unsigned i=0;i<17;++i){uint64_t value=0;unsigned bits=0;CHECK(!api->get_reg(cpu,i==16?25:i,&value,&bits) && bits==32);record(value);}
        trace.write(reinterpret_cast<const char*>(accepted.data()),accepted.size());CHECK(trace);
        size_t size=0;int rc=api->save(cpu,nullptr,0,&size);CHECK((!rc || rc==-ENOSPC) && size>288);std::vector<uint8_t> blob(size);CHECK(!api->save(cpu,blob.data(),blob.size(),&size));
        record(size);trace.write(reinterpret_cast<const char*>(blob.data()),blob.size());CHECK(trace);
    };
    LqLiveReceipt future{};std::shared_ptr<Scheduler::Timer> pump;
    auto arm=[&]{scheduler.setTimer(pump,edge(done+1),LockstepSync::Quiet,++version);};
    pump=Scheduler::makeSettledTimer([&]{
        CHECK(!future.token && scheduler.nowNs()==edge(done+1));LqCpuCheckedRun result{};
        if(candidate){LqLiveReceipt out{};CHECK(!live->execute(cpu,0,1,scheduler.nowNs()*1000,revision,sizeof(out),&out) && !out.prepare_status && out.run_status>=0);result=out.run;}
        else CHECK(!api->run(cpu,1,&result));
        CHECK(result.has_stop && !result.time_status && result.result.cycles<=1);done+=result.result.cycles;
        uint32_t word=0;std::memcpy(&word,accepted.data()+8,4);
        if(kind==L"irq" && word && !cleared){
            if(candidate){LqLiveReceipt out{};CHECK(!ingress->irq(cpu,5,0,scheduler.nowNs()*1000,revision,sizeof(out),&out) && out.revision==revision+1);revision=out.revision;}
            else CHECK(!api->set_irq(cpu,5,false));cleared=true;
        }
        if(done<96)arm();
    });
    if(candidate)scheduler.setBeforeEventCallback([&](uint64_t now,const Scheduler::Timer *timer){
        if(!future.token || timer==pump.get())return;
        CHECK(now==scheduler.nowNs());const int64_t cutoff=now?int64_t((now-1)*1000):-1;
        const uint64_t expected=lq_clock_budget(&initial,cutoff);
        LqLiveReceipt out,prior;std::memset(&out,0xa5,sizeof(out));prior=out;uint32_t value=31;
        CHECK(ingress->write(cpu,0x21000040,&value,4,now*1000,revision,sizeof(out),&out)==-EBUSY && !std::memcmp(&out,&prior,sizeof(out)));
        CHECK(ingress->recover(cpu,future.token,cutoff,now*1000,revision+1,sizeof(out),&out)==-EXDEV && !std::memcmp(&out,&prior,sizeof(out)));
        CHECK(ingress->recover(cpu,future.token,int64_t(now*1000),now*1000,revision,sizeof(out),&out)==-EINVAL && !std::memcmp(&out,&prior,sizeof(out)));
        CHECK(!ingress->recover(cpu,future.token,cutoff,now*1000,revision,sizeof(out),&out) && !out.token && !out.prepare_status);
        CHECK(out.end_cycles==startCycles+expected && out.raw_work>=future.raw_work);
        if(expected)CHECK(out.raw_work>future.raw_work);
        done=expected;future={};CHECK(accepted==privateRam);arm();
    });
    const uint64_t at=timing==L"origin"?edge(0)+1:timing==L"tie"?edge(64):edge(13)-(timing==L"between");
    auto open=Scheduler::makeSettledTimer([&]{
        if(candidate){const auto origin=accepted;CHECK(!live->execute(cpu,1,64,scheduler.nowNs()*1000,revision,sizeof(future),&future) && future.token && !future.prepare_status && future.end_cycles==startCycles+64);CHECK(accepted==origin);
            scheduler.setTimer(pump,edge(64),LockstepSync::Quiet,++version);
        }else arm();
        // Insert AFTER execution: the earlier input was not in the queue when
        // the private block ran. FIFO observers must still see accepted state.
        scheduler.scheduleAt(at,[&]{
            ++inputs;const int64_t cutoff=scheduler.nowNs()?int64_t((scheduler.nowNs()-1)*1000):-1;
            const uint64_t expected=lq_clock_budget(&initial,cutoff);
            CHECK(!future.token && done==expected); // producer knows no recovery API
            snapshot(0x4245464f5245);
            if(kind==L"dma"){
                uint32_t value=31;
                if(candidate){LqLiveReceipt out,prior;std::memset(&out,0xa5,sizeof(out));prior=out;
                    CHECK(ingress->write(cpu,0,&value,4,scheduler.nowNs()*1000,revision,sizeof(out),&out)==-EACCES && !std::memcmp(&out,&prior,sizeof(out)));
                    CHECK(!ingress->write(cpu,0x21000040,&value,4,scheduler.nowNs()*1000,revision,sizeof(out),&out) && out.revision==revision+1);revision=out.revision;CHECK(accepted==privateRam);
                    prior=out;const auto before=accepted;value=63;
                    CHECK(ingress->write(cpu,0x21000040,&value,4,scheduler.nowNs()*1000,revision-1,sizeof(out),&out)==-EXDEV && !std::memcmp(&out,&prior,sizeof(out)) && accepted==before && privateRam==before);
                    std::thread foreign([&]{CHECK(ingress->write(cpu,0x21000040,&value,4,scheduler.nowNs()*1000,revision,sizeof(out),&out)==-EPERM && !std::memcmp(&out,&prior,sizeof(out)));});foreign.join();
                }else {put(accepted,64,value);CHECK(!api->invalidate(cpu,0x20000040,4));}
            }else if(kind==L"irq"){
                if(candidate){LqLiveReceipt out{};CHECK(!ingress->irq(cpu,5,1,scheduler.nowNs()*1000,revision,sizeof(out),&out) && out.revision==revision+1);revision=out.revision;}
                else CHECK(!api->set_irq(cpu,5,true));
            }
            snapshot(0x4146544552);
        },LockstepSync::Hard);
        scheduler.scheduleAt(at,[&]{++observers;CHECK(inputs==1 && !future.token);snapshot(0x4f425345525645);},LockstepSync::Quiet);
    });
    scheduler.setTimer(open,edge(0),LockstepSync::Quiet,1);scheduler.runUntil(edge(97));
    CHECK(done==96 && inputs==1 && observers==1 && !future.token);CHECK(kind!=L"irq" || cleared);snapshot(0x46494e414c);
    trace.close();CHECK(trace);
    std::ofstream state{std::filesystem::path(argv[8])};state<<"{\"passed\":true,\"done\":"<<done<<",\"inputs\":"<<inputs<<",\"observers\":"<<observers<<",\"inputNs\":"<<at<<",\"endNs\":"<<scheduler.nowNs()<<"}\n";state.close();CHECK(state);
    for(unsigned retry=0;;++retry){int rc=api->close(&cpu);if(!rc)break;CHECK(retry<1000 && (rc==-EAGAIN || rc==-EBUSY));std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    std::puts("Live ingress passed: prefix before input; DMA/IRQ revision; FIFO observer; closed=1");return 0;
}
