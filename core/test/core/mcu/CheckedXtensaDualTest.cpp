// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "mcu/lqemu/CheckedCpuService.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include <array>
#include <cerrno>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>
using namespace lasecsimul::mcu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F> static void retry(F action){
    const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    for(;;){int status=action();if(!status)return;CHECK(status==-EAGAIN || status==-EBUSY);CHECK(std::chrono::steady_clock::now()<until);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
}
static auto bank(const std::filesystem::path& file){
    std::ifstream input(file,std::ios::binary);CHECK(input);
    auto data=std::make_shared<std::vector<uint8_t>>(std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>());
    CHECK(!data->empty() && data->size()<=4096);data->resize(4096);return data;
}
static void exactly(lqemu::CheckedCpuSession& cpu,uint64_t units){
    for(unsigned attempts=0;units;++attempts){
        CHECK(attempts<64);LqCpuCheckedRun result{};CHECK(cpu.run(units,result)==0 && result.has_stop && !result.time_status);
        CHECK(result.result.cycles<=units);units-=result.result.cycles;
    }
}
static uint64_t a2(lqemu::CheckedCpuSession& cpu){uint64_t value=0;unsigned bits=0;CHECK(cpu.getReg(3,value,bits)==0 && bits==32);return value;}
static int test(int argc,wchar_t** argv){
    CHECK(argc==13);CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];
    const uint32_t signature=std::stoul(argv[4]),zero=std::stoul(argv[5]),after=std::stoul(argv[6]);
    const uint32_t sharedBase=std::stoul(argv[9]),patchBase=std::stoul(argv[10]),identity=std::stoul(argv[11]);
    auto profile=loadCheckedFirmwareFile(file);
    auto service=std::make_shared<lqemu::CheckedCpuService>(profile.library,std::vector<lqemu::CheckedCpuService::Core>{{profile.model,profile.descriptor},{profile.model,profile.descriptor}});
    profile.memory.clear();retry([&]{return service->start();});CHECK(service->coreCount()==2 && (service->flags()&LQ_CPU_SERVICE_MULTIPLE_CORES));
    lqemu::CheckedCpuSession::Callbacks callbacks{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected MMIO");},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){throw std::runtime_error("unexpected MMIO");}};
    for(unsigned epoch=0;epoch<4;++epoch){
        std::cerr<<"DUAL epoch="<<epoch<<" begin\n";
        LqCpuServiceTimeSample anchor{};CHECK(service->beginTime(anchor)==0 && !anchor.bound);
        std::array<CheckedFirmware,2> images{loadCheckedFirmwareFile(file),loadCheckedFirmwareFile(file)};
        std::shared_ptr<void> sharedData;
        for(const auto& source:images[0].memory)if(source.access&LQ_ACCESS_WRITE){
            sharedData=source.bytes?std::shared_ptr<void>(source.bytes):source.owner;
            for(auto& target:images[1].memory)if(target.base==source.base){CHECK(target.size==source.size && target.access==source.access);target=source;}
        }
        CHECK(sharedData);
        std::weak_ptr<void> dataLease=sharedData,privateLease;
        std::array<std::unique_ptr<lqemu::CheckedCpuSession>,2> cpus;
        auto code=bank(argv[7]),patch=bank(argv[8]);
        privateLease=patch;
        for(unsigned i=0;i<2;++i){
            cpus[i]=std::make_unique<lqemu::CheckedCpuSession>(service,i,callbacks);CHECK(cpus[i]->start()==0);
            for(auto& map:images[i].memory){
                if(map.bytes){CHECK(cpus[i]->map(map.base,map.bytes,map.access)==0);}
                else{CHECK(cpus[i]->mapStorage(map.base,map.size,map.host,map.owner,map.access)==0);}
            }
            CHECK(cpus[i]->map(sharedBase,code,LQ_ACCESS_READ|LQ_ACCESS_EXEC)==0);
            CHECK(cpus[i]->reset(LQ_RESET_POWER)==0 && cpus[i]->setReg(0,*images[i].entryPoint)==0);
            images[i].memory.clear();
        }
        CHECK(cpus[0]->map(sharedBase+0x2000,code,LQ_ACCESS_READ|LQ_ACCESS_WRITE)==0);
        CHECK(cpus[0]->map(patchBase,patch,LQ_ACCESS_READ|LQ_ACCESS_EXEC)==0);
        // Both CPUs resident/runnable, deterministic alternating grants.
        std::array<bool,2> sleeping{};
        for(unsigned turn=0;!sleeping[0] || !sleeping[1];++turn){
            CHECK(turn<128);const unsigned i=turn%2;if(sleeping[i])continue;
            LqCpuCheckedRun result{};int status=0;
            // Native maintenance/RCU kicks can return EXIT with zero units.
            // Retry at the same logical turn so host timing cannot change
            // the deliberately paired guest load/add/store schedule.
            for(unsigned retryCount=0;;++retryCount){
                CHECK(retryCount<32);status=cpus[i]->run(1,result);
                if(status==0 && result.has_stop && !result.result.cycles && result.result.stop==LQ_STOP_EXIT)continue;
                break;
            }
            CHECK(status==0 || (status==LQ_CPU_RUN_SERVICE && result.native_service==LQ_CPU_SERVICE_FRONTIER));
            CHECK(!result.time_status);if(status==0){CHECK(result.has_stop);sleeping[i]=result.result.stop==LQ_STOP_SLEEP;if(sleeping[i])CHECK(result.result.pc==after);}
        }
        // Deliberately racy plain load/add/store: the lockstep schedule makes
        // both cores read the initial word before either writes (lost update).
        uint32_t value=0;CHECK(cpus[0]->debugAccess(signature,&value,4,false)==0 && value==0x11223345);
        CHECK(cpus[1]->debugAccess(zero,&value,4,false)==0 && value==42);
        for(unsigned i=0;i<2;++i){CHECK(cpus[i]->reset(LQ_RESET_POWER)==0 && cpus[i]->setReg(0,identity)==0);exactly(*cpus[i],1);CHECK(a2(*cpus[i])==(i?0xabab:0xcdcd));}
        CHECK(cpus[1]->setReg(0,sharedBase)==0);exactly(*cpus[1],2);CHECK(a2(*cpus[1])==77);
        CHECK(cpus[0]->setReg(0,patchBase+8)==0);exactly(*cpus[0],4);
        CHECK((*code)[1]==0xa0 && (*code)[2]==0x58);
        // No reset, debugger write or explicit invalidation between these runs.
        exactly(*cpus[1],2);const auto actual=a2(*cpus[1]);
        if(actual!=88)throw std::runtime_error("SHARED CODE STALE actual="+std::to_string(actual)+" expected=88");
        uint64_t checkedPc=0;unsigned checkedBits=0;CHECK(cpus[1]->getReg(0,checkedPc,checkedBits)==0 && checkedPc==sharedBase);
        std::cerr<<"DUAL coherent; close core0\n";
        sharedData.reset();patch.reset();retry([&]{return cpus[0]->close();});CHECK(privateLease.expired() && !dataLease.expired());
        std::cerr<<"DUAL core0 closed; run core1\n";
        uint64_t pc=0;unsigned bits=0;CHECK(cpus[1]->getReg(0,pc,bits)==0);
        value=0;CHECK(cpus[1]->debugAccess(sharedBase,&value,4,false)==0);
        std::cerr<<"DUAL peer pc="<<std::hex<<pc<<" instruction="<<value<<std::dec<<'\n';
        CHECK(service->close()==-EBUSY);exactly(*cpus[1],2);CHECK(a2(*cpus[1])==88);
        CHECK(cpus[1]->debugAccess(signature,&value,4,false)==0 && value==0x11223345);
        lqemu::CheckedCpuSession rebound(service,0,callbacks);CHECK(rebound.start()==0);
        std::cerr<<"DUAL core0 rebound; close empty core0\n";
        uint64_t cycles=1;CHECK(rebound.cycles(cycles)==0 && !cycles);
        value=0xfeedface;CHECK(rebound.debugAccess(sharedBase,&value,4,false)==-ENXIO && value==0xfeedface);
        retry([&]{return rebound.close();});std::cerr<<"DUAL close core1\n";retry([&]{return cpus[1]->close();});CHECK(dataLease.expired());
        std::cerr<<"DUAL sample closed cores\n";
        // Removing the last peer map can leave queued native AS/TLB work on
        // the already dormant core. Read-only sample must refuse that work;
        // begin is the explicit mutating boundary which drains the cohort.
        CHECK(service->beginTime(anchor)==0);
        for(unsigned i=0;i<2;++i){LqCpuServiceTimeSample sample{};CHECK(service->sampleTime(i,sample)==0 && !sample.bound && !sample.session_cycles && sample.generation==(epoch+1)*(i?1:2));}
    }
    retry([&]{return service->close();});CHECK(service->closed());
    std::cout<<"XTENSA DUAL model="<<profile.model<<" epochs=4 cores=2 shared=coherent prid=distinct tb=guest-write close=independent rebind=clean\n";return 0;
}
int wmain(int argc,wchar_t** argv){try{if(argc==13 && std::wstring(argv[12])==L"worker"){int status=1;std::exception_ptr error;std::thread worker([&]{try{status=test(argc,argv);}catch(...){error=std::current_exception();}});worker.join();if(error)std::rethrow_exception(error);return status;}return test(argc,argv);}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
