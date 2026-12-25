// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cerrno>
#include <cwchar>
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "mcu/lqemu/CheckedCpuService.hpp"
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error(#x);}while(false)
static void put32(std::vector<uint8_t>& bytes,unsigned at,uint32_t value){std::memcpy(bytes.data()+at,&value,4);}
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==6);const unsigned mode=unsigned(std::wcstoul(argv[3],nullptr,10));CHECK(mode<=3);
    const unsigned firstGrant=unsigned(std::wcstoul(argv[5],nullptr,10));CHECK(firstGrant<=1);
    const bool shared=std::wcscmp(argv[4],L"service")==0;CHECK(shared||std::wcscmp(argv[4],L"exclusive")==0);
    std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(file)),{});CHECK(!descriptor.empty());
    CheckedCpuSession::Callbacks callbacks={
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected MMIO read");},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){throw std::runtime_error("unexpected MMIO write");}};
    std::shared_ptr<CheckedCpuService> service;std::unique_ptr<CheckedCpuSession> session;
    if(shared){
        service=std::make_shared<CheckedCpuService>(std::filesystem::path(argv[1]),std::vector<CheckedCpuService::Core>{{"cortex-m4f",descriptor}});
        for(unsigned tries=0;;++tries){int status=service->start();if(!status)break;CHECK(status==-EAGAIN&&tries<8000);Sleep(1);}
        session=std::make_unique<CheckedCpuSession>(service,0,callbacks);
    }else session=std::make_unique<CheckedCpuSession>(std::filesystem::path(argv[1]),"cortex-m4f",descriptor,callbacks);
    auto& cpu=*session;
    CHECK(cpu.start()==0);
    const auto module=GetModuleHandleW(std::filesystem::absolute(argv[1]).c_str());CHECK(module);
    using Control=void(*)(unsigned);using Stat=uint64_t(*)(unsigned);
    const auto control=reinterpret_cast<Control>(GetProcAddress(module,"lq_test_work_control"));
    const auto stat=reinterpret_cast<Stat>(GetProcAddress(module,"lq_test_work_stat"));CHECK(control&&stat);
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(4096);
    put32(*flash,0,0x20001000);put32(*flash,4,33);
    (*flash)[32]=1;(*flash)[33]=0x30; // ADDS r0,#1
    (*flash)[34]=0xfd;(*flash)[35]=0xe7; // B 32
    CHECK(cpu.map(0,flash,5)==0&&cpu.map(0x20000000,ram,3)==0&&cpu.reset(LQ_RESET_POWER)==0);
    LqCpuCheckedRun zero{};CHECK(cpu.run(0,zero)==0&&zero.has_stop&&!zero.time_status&&!zero.result.cycles);
    control(mode);
    LqCpuCheckedRun first{};CHECK(cpu.run(firstGrant,first)==0&&first.has_stop&&!first.time_status&&first.result.cycles==first.result.instructions&&first.result.cycles<=firstGrant);
    const auto queued=stat(0),executed=stat(1),queries=stat(2),drains=stat(3),producers=stat(4);
    const bool rejected=mode==3&&queued==1&&executed==0&&drains==0;
    CHECK(queries==1);
    if(mode==0)CHECK(!queued&&!executed&&!drains&&!producers);
    if(mode==1)CHECK(queued==1&&executed==1&&drains==1&&!producers);
    if(mode==2)CHECK(queued==1&&!executed&&!drains&&producers==1&&!first.result.cycles);
    if(mode==3)CHECK(rejected&&!first.result.cycles);
    if(mode==3)control(0); // Restore real queue processing before cleanup.
    unsigned completed=unsigned(first.result.cycles),stalls=0;
    while(completed<1){LqCpuCheckedRun run{};CHECK(cpu.run(1,run)==0&&run.has_stop&&!run.time_status&&run.result.cycles==run.result.instructions&&run.result.cycles<=1);
        if(!run.result.cycles)CHECK(++stalls<32);completed+=unsigned(run.result.cycles);}
    uint64_t r0=0,pc=0,cycles=0;unsigned bits=0;
    CHECK(cpu.getReg(0,r0,bits)==0&&bits==32&&r0==(mode?43u:1u));
    CHECK(cpu.getReg(15,pc,bits)==0&&pc==34&&cpu.cycles(cycles)==0&&cycles==1&&!cpu.takeCallbackFailure());
    if(mode!=0&&mode!=3)CHECK(stat(1)==1);
    for(unsigned tries=0;;++tries){const int status=cpu.close();if(!status)break;CHECK(status==-EAGAIN&&tries<8000);Sleep(1);}
    CHECK(cpu.closed());
    if(service){for(unsigned tries=0;;++tries){int status=service->close();if(!status)break;CHECK(status==-EAGAIN&&tries<8000);Sleep(1);}CHECK(service->closed());}
    std::cout<<"WORK_QUEUE={\"passed\":true,\"mode\":"<<mode<<",\"queuedAtFirst\":"<<queued<<",\"executedAtFirst\":"<<executed
        <<",\"drainsAtFirst\":"<<drains<<",\"producerThreads\":"<<producers<<",\"firstGrant\":"<<firstGrant<<",\"firstCycles\":"<<first.result.cycles
        <<",\"cycles\":"<<cycles<<",\"r0\":"<<r0<<",\"service\":"<<(shared?"true":"false")<<",\"negativeRejected\":"<<(rejected?"true":"false")<<",\"closed\":true}\n";
    return rejected?65:0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
