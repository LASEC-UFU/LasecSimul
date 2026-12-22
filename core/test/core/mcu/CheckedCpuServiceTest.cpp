// Real Core host + optional native service integration.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuService.hpp"
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include <cerrno>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do {if(!(x))throw std::runtime_error(std::string("check failed: ")+ #x);}while(0)
template<class F> static void complete(F operation)
{
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    for(;;){const int s=operation();if(!s)return;CHECK(s==-EAGAIN);CHECK(std::chrono::steady_clock::now()<end);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
}
static void put32(std::vector<uint8_t>& data,unsigned at,uint32_t value)
{for(unsigned i=0;i<4;++i)data[at+i]=static_cast<uint8_t>(value>>(8*i));}
struct Binding {
    std::unique_ptr<CheckedCpuSession> cpu;
    std::weak_ptr<std::vector<uint8_t>> flash;
    std::shared_ptr<std::vector<uint8_t>> ram;
    std::shared_ptr<unsigned> writes;
};
static Binding binding(std::shared_ptr<CheckedCpuService> service,unsigned slot,unsigned initial,bool throws)
{
    auto writes=std::make_shared<unsigned>(0);
    CheckedCpuSession::Callbacks callbacks{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected read");},
        [writes,initial,throws](uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult&){
            CHECK(address==0x40000000 && value==initial+1 && size==4 && cycle==3);++*writes;
            if(throws)throw std::runtime_error("service callback failure");
        }};
    auto cpu=std::make_unique<CheckedCpuSession>(service,slot,std::move(callbacks));CHECK(cpu->start()==0);
    auto flash=std::make_shared<std::vector<uint8_t>>(4096);auto ram=std::make_shared<std::vector<uint8_t>>(4096);
    put32(*flash,0,0x20001000);put32(*flash,4,9);
    (*flash)[8]=static_cast<uint8_t>(initial);(*flash)[9]=0x20;(*flash)[10]=1;(*flash)[11]=0x30;
    (*flash)[12]=8;(*flash)[13]=0x60;(*flash)[14]=0x10;(*flash)[15]=0x60;(*flash)[16]=0xfe;(*flash)[17]=0xe7;
    CHECK(cpu->map(0,flash,5)==0 && cpu->map(0x20000000,ram,3)==0 && cpu->mapMmio(0x40000000,4,3)==0);
    CHECK(cpu->reset(LQ_RESET_POWER)==0 && cpu->setReg(1,0x20000000)==0 && cpu->setReg(2,0x40000000)==0);
    return {std::move(cpu),flash,ram,writes};
}
static bool step(CheckedCpuSession& cpu)
{
    for(unsigned i=0;i<16;++i) {
        LqCpuCheckedRun run{};int status=cpu.run(1,run);
        if(status==LQ_CPU_RUN_SERVICE && run.native_service==LQ_CPU_SERVICE_FRONTIER) {
            CHECK(!run.has_stop && !run.result.cycles && !run.result.instructions);return false;
        }
        CHECK(status==0 && run.has_stop && !run.time_status);
        if(!run.result.cycles){CHECK(!run.result.instructions);continue;}
        CHECK(run.result.cycles==1 && run.result.instructions==1);return true;
    }
    throw std::runtime_error("no native progress");
}
int wmain(int argc,wchar_t** argv)
{
    try {
        CHECK(argc>=3);std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);
        std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(file)),{});CHECK(!descriptor.empty());
        const bool frontier=argc>3 && std::wstring(argv[3])==L"frontier";
        const bool throws=argc>3 && std::wstring(argv[3])==L"throw";
        auto service=std::make_shared<CheckedCpuService>(std::filesystem::path(argv[1]),std::vector<CheckedCpuService::Core>{{"cortex-m4f",descriptor},{"cortex-m4f",descriptor}});
        complete([&]{return service->start();});
        CHECK(service->flags()&LQ_CPU_SERVICE_MULTIPLE_CORES);
        CHECK(!(service->supportedOperations()&(LQ_CPU_SERVICE_TIMER_OPS|LQ_CPU_SERVICE_IDLE_OPS|LQ_CPU_SERVICE_CLOCK_OPS|LQ_CPU_SERVICE_SNAPSHOT_OPS)));
        auto peer=binding(service,1,17,false);for(unsigned i=0;i<4;++i)CHECK(step(*peer.cpu));
        uint64_t foreign=0x12345678;unsigned bits=0;int owner=0,closed=0;bool requested=false;
        std::thread thread([&]{owner=peer.cpu->getReg(0,foreign,bits);closed=service->close();requested=peer.cpu->requestExit();});thread.join();
        CHECK(owner==-EPERM && closed==-EPERM && foreign==0x12345678 && requested);
        Binding old;unsigned yields=0,exceptions=0;
        for(unsigned round=1;round<=64;++round) {
            auto current=binding(service,0,7+round%97,throws && round==1);
            if(old.cpu){CHECK(!old.cpu->requestExit());uint64_t canary=123;unsigned width=0;CHECK(old.cpu->getReg(0,canary,width)==-EBUSY && canary==123);old={};}
            CHECK(service->close()==-EBUSY);
            for(unsigned i=0;i<4;++i)while(!step(*current.cpu)) {
                CHECK(frontier);++yields;CHECK(peer.cpu->setReg(15,17)==0);
                for(unsigned n=0;n<8;++n)CHECK(step(*peer.cpu));
            }
            uint64_t result=0;CHECK(current.cpu->getReg(0,result,bits)==0 && result==8+round%97 && *current.writes==1);
            auto failure=current.cpu->takeCallbackFailure();CHECK(static_cast<bool>(failure)==(throws && round==1));exceptions+=!!failure;
            LqCpuIdleResult unsupported{123,true};CHECK(current.cpu->idle(1,unsupported)==-ENOTSUP && unsupported.cycles==123 && unsupported.wakeup);
            complete([&]{return current.cpu->close();});CHECK(current.cpu->close()==0 && current.flash.expired());old=std::move(current);
            CHECK(peer.cpu->setReg(15,11)==0 && step(*peer.cpu));
            if(!frontier){CHECK(peer.cpu->setReg(15,17)==0);for(unsigned n=0;n<3;++n)CHECK(step(*peer.cpu));}
            CHECK(peer.cpu->getReg(0,result,bits)==0 && result==18+round && *peer.writes==1 && (*peer.ram)[0]==18);
        }
        old={};complete([&]{return peer.cpu->close();});CHECK(peer.flash.expired());peer={};
        complete([&]{return service->close();});CHECK(service->closed() && service->close()==0);
        CHECK(frontier?yields>0:yields==0);CHECK(exceptions==(throws?1u:0u));
        std::cout<<"CORE_SERVICE sessions=65 cores=2 reusable=1 mappingsReleased=1 busyClosePreserved=1 ownerRefused=1 frontierYields="<<yields<<" callbackExceptions="<<exceptions<<" terminalClosed=1\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
