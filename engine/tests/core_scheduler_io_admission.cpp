// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuScheduler.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using mcu::lqemu::CheckedCpuScheduler;
#define CHECK(c) do{if(!(c))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #c);}while(0)
static std::vector<uint8_t> bytes(const std::filesystem::path& path)
{std::ifstream file(path,std::ios::binary);CHECK(file);return {std::istreambuf_iterator<char>(file),{}};}
static std::string hex(const std::vector<uint8_t>& bytes)
{const char* digits="0123456789abcdef";std::string out;for(auto b:bytes){out+=digits[b>>4];out+=digits[b&15];}return out;}
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==9);auto descriptor=bytes(argv[2]),image=bytes(argv[3]);CHECK(image.size()<=4096);
    const uint64_t hz=std::stoull(argv[4]),origin=std::stoull(argv[7]);const unsigned variant=std::stoul(argv[5]);CHECK(variant<9);
    const bool admitted=std::wstring(argv[8])==L"admitted";unsigned reads=0,publications=0;bool stopped=false;
    uint64_t previousBefore=0,maximumBeforeFirstIo=0,deferrals=0;unsigned beforeRuns=0;
    simulation::Scheduler scheduler(0,[]{return false;});scheduler.setRealTimeRate(std::stod(argv[6]));
    scheduler.configureAdaptiveTimeStep(10000,1,true);scheduler.setMaximumTimeStepNs(10000);
    if(origin)scheduler.runUntil(origin);
    LqClock clock{};CHECK(lq_clock_init(&clock,static_cast<LqTime>(origin*1000),hz));
    auto edge=[&](uint64_t cycles){LqTime ps=0;CHECK(lq_clock_edge(&clock,cycles,&ps));return uint64_t(ps)/1000+(ps%1000!=0);};
    uint64_t settled=origin;unsigned rejected=0;bool rejectNext=true;
    scheduler.setStableStepCallback([&](uint64_t at){settled=at;});
    scheduler.setTimeStepCallbacks({},[&](uint64_t begin,uint64_t end,bool boundary){
        if(!boundary && end-begin>100 && rejectNext){rejectNext=false;++rejected;return simulation::Scheduler::TimeStepDecision{false,4,true};}
        return simulation::Scheduler::TimeStepDecision{true,0,true};
    });
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(4096);
    std::copy(image.begin(),image.end(),flash->begin());nlohmann::json events=nlohmann::json::array(),observers=nlohmann::json::array();
    std::unique_ptr<CheckedCpuScheduler> driver;CheckedCpuScheduler::Result result;std::exception_ptr observerFailure;
    struct Cleanup {std::function<void()> action;~Cleanup(){try{action();}catch(const std::exception& e){std::cerr<<"test cleanup failed: "<<e.what()<<'\n';}}};
    Cleanup cleanup{[&]{if(driver && scheduler.hasOwnerWorker()){
        scheduler.pause();scheduler.submitOwnerTask([&]{const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(5);int status;
            do{status=driver->abort();if(status)std::this_thread::sleep_for(std::chrono::milliseconds(1));}while(status && std::chrono::steady_clock::now()<end);
            CHECK(!status);driver.reset();}).get();}}};
    auto record=[&](uint32_t a,uint32_t v,unsigned size,uint64_t at,bool write){
        CHECK(at==scheduler.nowNs() && at==settled);
        events.push_back({{"at",at},{"address",a},{"value",v},{"size",size},{"write",write}});
    };
    scheduler.pause();scheduler.start();
    scheduler.submitOwnerTask([&]{
        driver=std::make_unique<CheckedCpuScheduler>(scheduler,argv[1],"cortex-m4f",descriptor,
            CheckedCpuScheduler::Board{
                [&](uint32_t a,unsigned size,uint64_t at){const uint32_t value=(size==2?0xab00u:0x12340000u)|++reads;
                    record(a,value,size,at,false);return CheckedCpuScheduler::Read{value,[&]{++publications;}};},
                [&](uint32_t a,uint32_t value,unsigned size,uint64_t at){record(a,value,size,at,true);++publications;},
                [&](uint64_t){uint64_t cycles=0;CHECK(!driver->session().cycles(cycles));
                    if(events.empty())maximumBeforeFirstIo=std::max(maximumBeforeFirstIo,cycles-previousBefore);
                    previousBefore=cycles;++beforeRuns;CHECK(!driver->session().invalidate(0x20000000,4));}
            },[&](const auto& final){result=final;stopped=true;scheduler.pause();},64,
            admitted?CheckedCpuScheduler::Inputs::Discrete:CheckedCpuScheduler::Inputs::Continuous);
        CHECK(!driver->start([&](auto& cpu){int status=cpu.map(0,flash,5);if(!status)status=cpu.map(0x20000000,ram,3);
            if(!status)status=cpu.mapMmio(0x40000000,4096,3);if(!status)status=cpu.reset(LQ_RESET_POWER);
            if(!status && variant==8)status=cpu.setReg(2,0x40000000);return status;}));
        CHECK(!driver->setFrequency(hz));
        for(uint64_t unit:{7,20,23,35,36,37,38,39,40,41,43,49,60}){
            scheduler.scheduleAt(edge(unit),[&,unit]{
                try{
                uint64_t cycles=0;CHECK(!driver->session().cycles(cycles));std::vector<uint64_t> regs;
                for(unsigned i=0;i<17;++i){uint64_t value=0;unsigned bits=0;CHECK(!driver->session().getReg(i==16?25:i,value,bits));regs.push_back(value);}
                observers.push_back({{"unit",unit},{"cycles",cycles},{"registers",regs},{"ramHex",hex(*ram)},{"events",events.size()}});
                }catch(...){observerFailure=std::current_exception();scheduler.pause();}
            },simulation::LockstepSync::Quiet);
        }
        if(variant==6 || variant==7)scheduler.scheduleAt(edge((variant==7?20:39)+1),[&]{
            CHECK(!driver->session().setIrq(0,true) && !driver->session().setIrq(0,false));});
        scheduler.scheduleAt(origin+30000,[&]{CHECK(driver->requestStop());});
    }).get();
    scheduler.resume();const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(20);
    while(!scheduler.isPaused()){CHECK(std::chrono::steady_clock::now()<end);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    scheduler.submitOwnerTask([&]{
        if(observerFailure)std::rethrow_exception(observerFailure);
        if(result.exception)std::rethrow_exception(result.exception);
        if(result.status || !stopped || !result.cancelled)std::cerr<<"stopped="<<stopped<<" status="<<result.status<<" cancelled="<<result.cancelled<<" instructions="<<result.instructions<<'\n';
        CHECK(stopped && !result.status && result.cancelled && result.instructions==(variant==8?3:variant>=6?49:variant==3?45:variant==4?41:43));
        CHECK(events.size()==(variant==8?2:variant>=6?5:4) && reads==(variant==8?1:2) && publications==events.size() && observers.size()==13);
        if(variant==8)CHECK(events[0]["at"]==edge(1) && events[1]["at"]==edge(2));
        LqCpuIoAdmissionState state{};if(admitted){CHECK(!driver->session().ioAdmission(state) && !(state.flags&LQ_CPU_IO_ADMISSION_ENABLED));
            deferrals=state.deferrals;CHECK(state.revision && (variant==8?maximumBeforeFirstIo==0:maximumBeforeFirstIo>1));}else CHECK(maximumBeforeFirstIo<=1);
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);int status;
        do{status=driver->close();if(status)std::this_thread::sleep_for(std::chrono::milliseconds(1));}while(status && std::chrono::steady_clock::now()<deadline);CHECK(!status);
        driver.reset();
    }).get();scheduler.stop();
    std::cout<<"schedulerAdmission="<<nlohmann::json{{"passed",true},{"admitted",admitted},{"events",events},{"observers",observers},
        {"instructions",result.instructions},{"ramHex",hex(*ram)},{"rejected",rejected},{"shutdownClean",true},
        {"beforeRuns",beforeRuns},{"maximumBeforeFirstIo",maximumBeforeFirstIo},{"deferrals",deferrals}}.dump()<<'\n';return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
