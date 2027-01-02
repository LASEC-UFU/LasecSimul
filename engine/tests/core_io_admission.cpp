// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "mcu/lqemu/CheckedCpuService.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
using namespace lasecsimul::mcu::lqemu;
static bool expect_bad;
static unsigned (*creates)();
#define CHECK(c) do{if(!(c))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #c);}while(0)
static std::vector<uint8_t> bytes(const std::filesystem::path& path)
{std::ifstream file(path,std::ios::binary);CHECK(file);return {std::istreambuf_iterator<char>(file),{}};}
template<class Close> static void closeUntil(Close close)
{
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(5);int status;
    do{status=close();if(status){CHECK(status==-EAGAIN || status==-EBUSY);std::this_thread::sleep_for(std::chrono::milliseconds(1));}}
    while(status && std::chrono::steady_clock::now()<end);CHECK(!status);
}
int wmain(int argc,wchar_t **argv){try{
    CHECK(argc==6);const auto descriptor=bytes(argv[2]),image=bytes(argv[3]);CHECK(image.size()<=4096);
    const std::wstring mode=argv[4];const bool shared=mode==L"service" || mode==L"two" || mode==L"pending-service" || mode==L"bad-service";
    expect_bad=mode==L"bad-exclusive" || mode==L"bad-service";
    if(expect_bad){auto module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);CHECK(module);
        creates=reinterpret_cast<unsigned(*)()>(GetProcAddress(module,"lq_test_creates"));CHECK(creates);}
    const bool two=mode==L"two",pendingOnly=mode==L"pending-service" || mode==L"pending-exclusive";
    const bool expected=std::wstring(argv[5])==L"1";const unsigned count=two?2:1;
    std::shared_ptr<CheckedCpuService> service;
    if(shared){std::vector<CheckedCpuService::Core> profiles(count,{"cortex-m4f",descriptor,!two});
        service=std::make_shared<CheckedCpuService>(argv[1],std::move(profiles));closeUntil([&]{return service->start();});}
    std::array<std::unique_ptr<CheckedCpuSession>,2> sessions;
    std::array<std::shared_ptr<std::vector<uint8_t>>,2> flash,ram;
    std::array<uint64_t,2> allowed{};std::array<unsigned,2> callbacks{},reads{};
    for(unsigned core=0;core<count;++core){
        CheckedCpuSession::Callbacks host{
            [&,core](uint32_t,unsigned size,uint64_t cycle,LqMmioResult&){CHECK(cycle<=allowed[core]);++callbacks[core];return (size==2?0xab00u:0x12340000u)|++reads[core];},
            [&,core](uint32_t,uint32_t,unsigned,uint64_t cycle,LqMmioResult&){CHECK(cycle<=allowed[core]);++callbacks[core];}};
        if(shared)sessions[core]=std::make_unique<CheckedCpuSession>(service,core,std::move(host));
        else sessions[core]=std::make_unique<CheckedCpuSession>(argv[1],"cortex-m4f",descriptor,std::move(host));
        auto& cpu=*sessions[core];CHECK(!cpu.supportsIoAdmission());CHECK(!cpu.start());
        flash[core]=std::make_shared<std::vector<uint8_t>>(4096);std::copy(image.begin(),image.end(),flash[core]->begin());
        ram[core]=std::make_shared<std::vector<uint8_t>>(4096);
        CHECK(!cpu.map(0,flash[core],5) && !cpu.map(0x20000000,ram[core],3) && !cpu.mapMmio(0x40000000,4096,3));
        CHECK(!cpu.reset(LQ_RESET_POWER) && cpu.supportsIoAdmission()==expected);
        LqCpuIoAdmissionState state,sentinel;std::memset(&sentinel,0xa5,sizeof(sentinel));state=sentinel;
        if(!expected){CHECK(cpu.ioAdmission(state)==-ENOTSUP && !std::memcmp(&state,&sentinel,sizeof(state)));}
        else CHECK(!cpu.ioAdmission(state) && state.generation && !state.flags);
    }
    if(two && expected){
        LqCpuIoAdmissionState a,b,snapshot;CHECK(!sessions[0]->ioAdmission(a) && !sessions[1]->ioAdmission(b));
        CHECK(a.generation!=b.generation);
        LqCpuIoAdmissionConfig config{a.generation,a.revision,0,0,1,0};CHECK(!sessions[0]->configureIoAdmission(config,a));
        snapshot=b;CHECK(sessions[1]->configureIoAdmission(config,b)==-EINVAL && !std::memcmp(&b,&snapshot,sizeof(b)));
        CHECK(!sessions[1]->reset(LQ_RESET_POWER) && !sessions[1]->ioAdmission(b) && b.generation>snapshot.generation && !b.flags);
        CHECK(!sessions[0]->ioAdmission(snapshot) && !std::memcmp(&a,&snapshot,sizeof(a)));
    }else if(!two){
        auto& cpu=*sessions[0];bool finished=false,deferred=false;uint64_t instructions=0;
        for(unsigned calls=0;calls<128 && !finished;++calls){
            uint64_t before=0;CHECK(!cpu.cycles(before));
            if(expected){LqCpuIoAdmissionState state;CHECK(!cpu.ioAdmission(state));
                LqCpuIoAdmissionConfig config{state.generation,state.revision,allowed[0],allowed[0],1,0};CHECK(!cpu.configureIoAdmission(config,state));}
            else allowed[0]=before;
            LqCpuCheckedRun run{};CHECK(cpu.run(expected?64:1,run)>=0 && !run.time_status);instructions+=run.result.instructions;
            CHECK(!cpu.takeCallbackFailure());
            if(expected){LqCpuIoAdmissionState state;CHECK(!cpu.ioAdmission(state) && !state.error);
                if(state.flags&LQ_CPU_IO_ADMISSION_DEFERRED){CHECK(state.cycle>allowed[0]);deferred=true;
                    if(pendingOnly){CHECK(!callbacks[0]);break;}allowed[0]=state.cycle;}}
            finished=run.has_stop && run.result.stop==LQ_STOP_SLEEP;
        }
        if(pendingOnly)CHECK(expected && deferred && !callbacks[0]);
        else CHECK(finished && instructions==43 && callbacks[0]==4 && reads[0]==2 && (!expected || deferred));
    }
    for(unsigned core=0;core<count;++core){closeUntil([&]{return sessions[core]->close();});
        CHECK(sessions[core]->closed() && !sessions[core]->supportsIoAdmission());
        LqCpuIoAdmissionState state{};CHECK(sessions[core]->ioAdmission(state)==-EBUSY);}
    if(service)closeUntil([&]{return service->close();});
    CHECK(!expect_bad);
    std::cout<<"CORE IO ADMISSION passed=1 expected="<<expected<<" cores="<<count<<" pendingClose="<<pendingOnly<<" oldFallback="<<!expected<<" shutdown=clean\n";
    return 0;
}catch(const std::exception& error){
    if(expect_bad && creates && !creates() && std::string(error.what()).find("IO admission capability is incompatible")!=std::string::npos){
        std::cout<<"CORE IO ADMISSION passed=1 abiRejected=1 creates=0\n";return 0;}
    std::cerr<<error.what()<<'\n';return 1;}}
