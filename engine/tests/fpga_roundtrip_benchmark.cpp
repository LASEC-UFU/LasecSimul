// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "fpga/GhdlBackend.hpp"
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <stdexcept>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::fpga;
#define CHECK(x) do{if(!(x))throw std::runtime_error(#x);}while(false)
static uint64_t cpuNs(){FILETIME c,e,k,u;CHECK(GetProcessTimes(GetCurrentProcess(),&c,&e,&k,&u));
    const auto ticks=[](FILETIME t){return(uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;};return(ticks(k)+ticks(u))*100;}
int main(int argc,char** argv){try{
    CHECK(argc==4 || argc==5);const auto count=std::stoull(argv[3]);CHECK(count>=256 && count<=16384);
    const auto work=std::filesystem::absolute(argv[2]);CHECK(!std::filesystem::exists(work));std::filesystem::create_directories(work);
    const auto source=work/"roundtrip.vhd";
    {std::ofstream f(source);CHECK(f);f<<"library ieee; use ieee.std_logic_1164.all; entity roundtrip is port(a: in std_logic; b: out std_logic); end; architecture test of roundtrip is begin b <= "<<(argc==5?"not a":"a")<<"; end;\n";}
    GhdlBackendOptions options;options.vpiModulePath=argv[1];options.cacheRootDir=(work/"cache").string();
    GhdlBackend backend(options);RtlCompileRequest request;request.sources={source.string()};request.topEntity="roundtrip";
    request.inputBitCount=request.outputBitCount=1;const auto compiled=backend.compile(request);CHECK(compiled.ok);
    const auto old=SetThreadAffinityMask(GetCurrentThread(),DWORD_PTR(1)<<4);CHECK(old);
    struct Restore{DWORD_PTR mask;~Restore(){SetThreadAffinityMask(GetCurrentThread(),mask);}} restore{old};
    backend.start();const auto startup=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while(!backend.peerReady()){CHECK(backend.isRunning() && std::chrono::steady_clock::now()<startup);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    uint64_t time=0;
    const auto one=[&]{
        const auto expected=(time%2)?LogicValue::One:LogicValue::Zero;
        const std::array<GhdlChangeEntry,1> input{GhdlChangeEntry{0,0,expected}};
        backend.requestAdvanceTo(++time,input);
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        GhdlAdvanceReply reply;
        for(;;){reply=backend.pollReply();if(reply.ready)break;CHECK(backend.isRunning() && std::chrono::steady_clock::now()<deadline);backend.waitForReply();}
        CHECK(!reply.overflow && reply.reachedTimeNs==time && reply.outputChanges.size()==1);
        CHECK(reply.outputChanges[0].portIndex==1 && reply.outputChanges[0].bitIndex==0 && reply.outputChanges[0].value==expected);
    };
    for(unsigned i=0;i<64;++i)one();
    const auto cpuBefore=cpuNs();const auto begin=std::chrono::steady_clock::now();
    for(uint64_t i=0;i<count;++i)one();
    const auto seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();const auto cpu=cpuNs()-cpuBefore;
    backend.stop();CHECK(!backend.isRunning());CHECK(SetThreadAffinityMask(GetCurrentThread(),old));
    std::cout<<std::setprecision(17)<<"fpgaRoundtrip={\"passed\":true,\"commands\":"<<count<<",\"warmup\":64,\"wallSeconds\":"<<seconds
        <<",\"clientCpuNs\":"<<cpu<<",\"finalVirtualNs\":"<<time<<",\"exactReplies\":true,\"affinityRestored\":true,\"stopped\":true}\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
