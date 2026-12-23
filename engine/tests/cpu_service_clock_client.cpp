// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuService.hpp"
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "lqemu/time.h"
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <thread>
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
template<class F> static void complete(F operation){const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    for(;;){const int s=operation();if(!s)return;CHECK(s==-EAGAIN && std::chrono::steady_clock::now()<end);std::this_thread::sleep_for(std::chrono::milliseconds(1));}}
static void put(std::vector<uint8_t>& bytes,unsigned at,uint32_t value){for(unsigned i=0;i<4;++i)bytes.at(at+i)=static_cast<uint8_t>(value>>(8*i));}
static LqClock clockOf(const LqCpuClockState& s){return {s.now_ps,s.denominator,s.phase,s.period_num};}
// Independent small-input oracle: these campaigns stay below 2^32 ps,
// denominators below 1,000, and never need the product's long division.
static int compare(const LqClock* a,const LqClock* b){CHECK(a->hz<1000 && b->hz<1000);
    if(a->now_ps!=b->now_ps)return a->now_ps<b->now_ps?-1:1;
    const auto x=a->phase*b->hz,y=b->phase*a->hz;return x==y?0:x<y?-1:1;}
static bool advance(LqClock* a,uint64_t cycles){CHECK(cycles<1000 && a->period_num<1000000);
    const auto amount=a->phase+cycles*a->period_num;a->now_ps+=static_cast<int64_t>(amount/a->hz);a->phase=amount%a->hz;return true;}
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==5);const std::wstring mode=argv[4];const uint64_t resetHz=std::stoull(argv[3]);const unsigned count=mode==L"dual"?2:1;
    std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);CHECK(file.good());std::vector<uint8_t> descriptor{std::istreambuf_iterator<char>(file),{}};
    const bool required=mode==L"missing" || mode==L"dual-required";
    std::vector<CheckedCpuService::Core> profiles(count,{"cortex-m4f",descriptor,required});
    if(mode==L"dual-required")profiles.push_back({"cortex-m4f",descriptor,true});
    auto service=std::make_shared<CheckedCpuService>(argv[1],profiles);
    if(required){bool refused=false;try{complete([&]{return service->start();});}catch(const std::runtime_error&){refused=true;}
        CHECK(refused && service->closed());service.reset();
        profiles.assign(1,{"cortex-m4f",descriptor,false});service=std::make_shared<CheckedCpuService>(argv[1],profiles);
        complete([&]{return service->start();});complete([&]{return service->close();});
        std::cout<<"serviceClock capabilityRefusedBeforeCreate=1 fixedPlanStillUsable=1\n";return 0;}
    complete([&]{return service->start();});const bool supported=mode==L"normal";
    CHECK(service->supportsClock()==(count==1));LqCpuServiceTimeSample previous{};
    for(unsigned round=0;round<3;++round){
        LqCpuServiceTimeSample epoch{};const int begun=service->beginTime(epoch);
        CHECK(begun==(mode==L"legacy"?-ENOTSUP:0));
        if(begun==0){CHECK(epoch.own.frequency_hz==resetHz && epoch.global.frequency_hz==resetHz && !epoch.bound);
            if(round){auto before=clockOf(previous.own),after=clockOf(epoch.own);CHECK(compare(&after,&before)>=0);}}
        CheckedCpuSession cpu(service,0,{
            [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{throw std::runtime_error("unexpected MMIO read");},
            [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){throw std::runtime_error("unexpected MMIO write");}});
        CHECK(cpu.start()==0);auto rom=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(4096);
        put(*rom,0,0x20000ffc);put(*rom,4,0x101);
        for(unsigned i=0x100;i<0x120;i+=2){rom->at(i)=0;rom->at(i+1)=0xbf;}
        rom->at(0x120)=0x30;rom->at(0x121)=0xbf;
        CHECK(cpu.map(0,rom,5)==0 && cpu.map(0x20000000,ram,7)==0 && cpu.reset(LQ_RESET_POWER)==0);
        auto run=[&](unsigned n){unsigned done=0;for(unsigned i=0;i<64 && done<n;++i){LqCpuCheckedRun r{};CHECK(cpu.run(n-done,r)==0 && r.has_stop && !r.time_status);
            done+=static_cast<unsigned>(r.result.instructions);CHECK(r.result.instructions==r.result.cycles && done<=n);}CHECK(done==n);};
        run(5);uint64_t charged=0;CHECK(cpu.cycles(charged)==0 && charged==5);
        LqCpuClockState before{},after;std::memset(&after,0xa5,sizeof(after));std::array<uint8_t,sizeof(after)> pattern;std::memcpy(pattern.data(),&after,sizeof(after));
        if(!supported){CHECK(cpu.clock(after)==-ENOTSUP && !std::memcmp(&after,pattern.data(),sizeof(after)));
            CHECK(cpu.setFrequency(100000000,after)==-ENOTSUP && !std::memcmp(&after,pattern.data(),sizeof(after)));}
        else {
            CHECK(cpu.clock(before)==0 && before.frequency_hz==resetHz);LqClock expected=clockOf(epoch.own);CHECK(advance(&expected,5));
            auto current=clockOf(before);CHECK(compare(&current,&expected)==0);
            CHECK(cpu.setFrequency(0,after)==-EINVAL && !std::memcmp(&after,pattern.data(),sizeof(after)));
            CHECK(cpu.setFrequency(1000000000001ULL,after)==-EINVAL && !std::memcmp(&after,pattern.data(),sizeof(after)));
            std::exception_ptr failure;std::thread foreign([&]{try{CHECK(cpu.setFrequency(100000000,after)==-EPERM && !std::memcmp(&after,pattern.data(),sizeof(after)));}catch(...){failure=std::current_exception();}});foreign.join();if(failure)std::rethrow_exception(failure);
            int status=cpu.setFrequency(100000000,after);CHECK(status==0);
            auto changed=clockOf(after);CHECK(after.frequency_hz==100000000 && compare(&current,&changed)==0);
            uint64_t unchanged=0;CHECK(cpu.cycles(unchanged)==0 && unchanged==charged);
            LqCpuServiceTimeSample observed{};CHECK(service->sampleTime(0,observed)==0 && observed.own.frequency_hz==100000000 && observed.global.frequency_hz==100000000 && observed.session_cycles==5);
            run(7);CHECK(cpu.clock(after)==0);CHECK(advance(&changed,7));auto actual=clockOf(after);CHECK(compare(&changed,&actual)==0);
            auto write=[&](uint32_t address,uint32_t value){std::vector<uint8_t> code(16);code[0]=1;code[1]=0x48;code[2]=2;code[3]=0x49;code[4]=8;code[5]=0x60;code[6]=0xfe;code[7]=0xe7;put(code,8,value);put(code,12,address);
                CHECK(cpu.debugAccess(0x300,code.data(),code.size(),true)==0 && cpu.setReg(15,0x301)==0);run(3);};
            write(0xe000e014,99);write(0xe000e018,0);write(0xe000e010,5);CHECK(cpu.setReg(15,0x121)==0);run(1);
            LqCpuIdleResult idle{};int idleStatus=0;
            for(unsigned attempts=0;attempts<16 && !idle.cycles && !idle.wakeup;++attempts){idleStatus=cpu.idle(1000,idle);if(idleStatus)break;}
            std::cout<<"serviceClock timerStatus="<<idleStatus<<" timerCycles="<<idle.cycles<<" wake="<<idle.wakeup<<'\n';
            CHECK(idleStatus==0 && idle.cycles==99 && !idle.wakeup);
            CHECK(service->sampleTime(0,previous)==0 && previous.own.frequency_hz==100000000);
            CHECK(previous.session_cycles==121);std::cout<<"serviceClock round="<<round<<" resetHz="<<resetHz<<" hz=100000000 timerCycles="<<idle.cycles<<" cycles="<<previous.session_cycles<<" phase="<<previous.own.phase<<" timePs="<<previous.own.now_ps<<'\n';
        }
        complete([&]{return cpu.close();});CHECK(cpu.closed());
    }
    complete([&]{return service->close();});CHECK(service->closed());
    std::cout<<"serviceClock rounds=3 mode="<<std::string(mode.begin(),mode.end())<<" outputs=preserved owner=checked cleanup=closed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
