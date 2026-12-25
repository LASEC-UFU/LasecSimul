// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cerrno>
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error(#x);}while(false)
static void put32(std::vector<uint8_t>& bytes,uint32_t at,uint32_t value){std::memcpy(bytes.data()+at,&value,4);}
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==3||argc==4);const bool broken=argc==4;
    std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(file)),{});CHECK(!descriptor.empty());
    CheckedCpuSession cpu(std::filesystem::path(argv[1]),"cortex-m4f",descriptor,{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected MMIO read");},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){throw std::runtime_error("unexpected MMIO write");}});
    CHECK(cpu.start()==0);
    const auto module=GetModuleHandleW(std::filesystem::absolute(argv[1]).c_str());CHECK(module);
    using Count=uint64_t(*)();const auto count=reinterpret_cast<Count>(GetProcAddress(module,"lq_test_cache_flush_count"));
    constexpr uint32_t blocks=32760;
    auto flash=std::make_shared<std::vector<uint8_t>>(512*1024),ram=std::make_shared<std::vector<uint8_t>>(4096);
    put32(*flash,0,0x20001000);put32(*flash,4,33);
    for(uint32_t i=0;i<blocks;++i){const auto at=32+i*16;
        (*flash)[at]=1;(*flash)[at+1]=0x48; // LDR r0,[pc,#4], literal at +8
        (*flash)[at+2]=1;(*flash)[at+3]=0x30; // ADDS r0,#1
        (*flash)[at+4]=8;(*flash)[at+5]=0x60; // STR r0,[r1]
        (*flash)[at+6]=0xfe;(*flash)[at+7]=0xe7; // B .
    }
    CHECK(cpu.map(0,flash,5)==0&&cpu.map(0x20000000,ram,3)==0&&cpu.reset(LQ_RESET_POWER)==0&&cpu.setReg(1,0x20000000)==0);
    uint64_t checksum=0,total=0;uint64_t flushes[2]{};
    for(unsigned pass=0;pass<2;++pass){
        const uint32_t seed=pass?0x62000000:0x51000000;
        for(uint32_t i=0;i<blocks;++i)put32(*flash,32+i*16+8,seed+i+(broken&&!pass&&i==17));
        CHECK(cpu.invalidate(0,flash->size())==0);
        LqCpuCheckedRun sync{};CHECK(cpu.run(0,sync)==0&&sync.has_stop&&!sync.time_status&&!sync.result.cycles&&!sync.result.instructions);
        const auto before=count?count():0;
        for(uint32_t i=0;i<blocks;++i){
            const auto address=32+i*16;CHECK(cpu.setReg(15,address|1)==0);
            unsigned completed=0,stalls=0;
            while(completed<4){LqCpuCheckedRun run{};CHECK(cpu.run(4-completed,run)==0&&run.has_stop&&!run.time_status);
                CHECK(run.result.cycles==run.result.instructions&&run.result.cycles<=4-completed);
                CHECK(run.result.stop==LQ_STOP_BUDGET||run.result.stop==LQ_STOP_EXIT);
                if(!run.result.cycles)CHECK(++stalls<=16);else stalls=0;
                completed+=static_cast<unsigned>(run.result.cycles);total+=run.result.cycles;
                CHECK(!cpu.takeCallbackFailure());
                if(completed==4)CHECK(run.result.pc==address+6);
            }
            uint64_t value=0;unsigned width=0;uint32_t stored=0;std::memcpy(&stored,ram->data(),4);
            CHECK(cpu.getReg(0,value,width)==0&&width==32&&value==seed+i+1&&stored==seed+i+1);
            checksum+=value;
        }
        if(count)flushes[pass]=count()-before;
    }
    uint64_t cycles=0;CHECK(cpu.cycles(cycles)==0&&cycles==total&&cycles==uint64_t(blocks)*8);
    for(unsigned tries=0;;++tries){const int status=cpu.close();if(!status)break;CHECK(status==-EAGAIN&&tries<8000);Sleep(1);}
    CHECK(cpu.closed());
    std::cout<<"CACHE_PRESSURE={\"passed\":true,\"blocks\":"<<blocks<<",\"passes\":2,\"cycles\":"<<cycles<<",\"checksum\":"<<checksum
             <<",\"counterAvailable\":"<<(count?"true":"false")<<",\"firstPassFlushes\":"<<flushes[0]<<",\"secondPassFlushes\":"<<flushes[1]<<",\"closed\":true}\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
