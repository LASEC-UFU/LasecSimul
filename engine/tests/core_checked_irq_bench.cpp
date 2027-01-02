// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "mcu/McuComponent.hpp"
#include "mcu/lqemu/CheckedStm32TimerAdapter.hpp"
#include <windows.h>
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>
#include <thread>
#include <vector>
using namespace lasecsimul;
using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
static uint64_t cpuNs(){FILETIME c,e,k,u;CHECK(GetProcessTimes(GetCurrentProcess(),&c,&e,&k,&u));
    auto ticks=[](FILETIME v){return uint64_t(v.dwLowDateTime)|(uint64_t(v.dwHighDateTime)<<32);};return (ticks(k)+ticks(u))*100;}
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc>=10 && argc<=12);const uint64_t duration=std::stoull(argv[4])*1000000,warmup=std::stoull(argv[5])*1000000;
    const std::wstring backend=argc>=11?argv[10]:L"exclusive";CHECK(backend==L"exclusive" || backend==L"service");
    const bool service=backend==L"service",snapshot=argc==12;
    const auto hz=std::stoull(argv[6]);const double factor=std::stod(argv[7]);const bool profile=std::stoul(argv[8])!=0;const unsigned cpu=std::stoul(argv[9]);
    CHECK(duration && warmup && duration<=10000000000ULL && warmup<=1000000000ULL && cpu<sizeof(DWORD_PTR)*8);
    CHECK((hz==1000 || hz==10000 || hz==100000) && duration%(1000000000/hz)==0 && warmup%(1000000000/hz)==0);
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(file);
    uint8_t* ram=nullptr;size_t ramSize=0;for(const auto& region:image.memory)if(region.base==0x20000000){ram=static_cast<uint8_t*>(region.host);ramSize=region.size;}CHECK(ram && ramSize>=8);
    std::vector<uint8_t> warmRam,endRam;
    auto word=[&](unsigned index){uint32_t value;std::memcpy(&value,ram+4*index,4);return value;};
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    auto adapter=mcu::lqemu::makeCheckedStm32TimerAdapter(image.descriptor);
    session.components().registerFactory("irq",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    const auto chip=session.addComponent("irq",{});auto& scheduler=session.scheduler();scheduler.setRealTimeRate(factor);scheduler.setProfilingEnabled(profile);scheduler.pause();scheduler.start();
    DWORD_PTR affinity=0;bool restored=false;
    struct Restore {std::function<void()> action;~Restore(){try{action();}catch(...){}}} restore{[&]{if(affinity && !restored && scheduler.hasOwnerWorker())scheduler.submitOwnerTask([&]{CHECK(SetThreadAffinityMask(GetCurrentThread(),affinity));restored=true;}).get();}};
    scheduler.submitOwnerTask([&]{affinity=SetThreadAffinityMask(GetCurrentThread(),DWORD_PTR(1)<<cpu);CHECK(affinity);}).get();
    if(service){std::vector<mcu::CheckedMcuLaunch> group;group.push_back({chip,std::move(image)});session.loadCheckedMcuFirmwareGroup(std::move(group));}
    else session.loadCheckedMcuFirmware(chip,std::move(image));
    auto advance=[&](uint64_t end){scheduler.scheduleAt(end,[&]{scheduler.pause();});scheduler.resume();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(90);
        while(!scheduler.isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        scheduler.submitOwnerTask([&]{CHECK(scheduler.nowNs()==end && session.mcuComponentForTesting(chip)->firmwareRunning() && word(1)==44);}).get();};
    advance(warmup);const uint64_t before=word(0);CHECK(before==warmup/(1000000000/hz)-1);
    std::string profileStartLogs;scheduler.submitOwnerTask([&]{profileStartLogs=session.mcuComponentForTesting(chip)->qemuLogs();}).get();
    if(snapshot)scheduler.submitOwnerTask([&]{warmRam.assign(ram,ram+ramSize);}).get();
    scheduler.resetMetrics();const uint64_t cpuBefore=cpuNs();const auto start=std::chrono::steady_clock::now();advance(warmup+duration);
    const double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();const uint64_t hostCpu=cpuNs()-cpuBefore,after=word(0);
    CHECK(after-before==duration/(1000000000/hz));const auto metrics=scheduler.metrics();
    if(snapshot)scheduler.submitOwnerTask([&]{endRam.assign(ram,ram+ramSize);}).get();
    scheduler.submitOwnerTask([&]{CHECK(SetThreadAffinityMask(GetCurrentThread(),affinity));restored=true;}).get();
    session.stopSimulation();
    // CheckedCpuScheduler publishes its final batch/refusal counters from the
    // completion callback while stopFirmware drains the owner. Capture logs
    // after that drain so the benchmark can tell whether the measured run used
    // accepted windows instead of silently reporting only its startup profile.
    const std::string mcuLogs=session.mcuComponentForTesting(chip)->qemuLogs();
    session.shutdown();
    nlohmann::json nativeProfile=nullptr;
    if(profile){
        auto metric=[&](const std::string& logs,std::string_view name){const auto key=std::string(name)+"=";const auto at=logs.rfind(key);CHECK(at!=std::string::npos);
            const auto begin=at+key.size(),end=logs.find_first_not_of("0123456789",begin);CHECK(end!=begin);
            return std::stoull(logs.substr(begin,end==std::string::npos?end:end-begin));};
        auto delta=[&](std::string_view name){const auto start=metric(profileStartLogs,name),end=metric(mcuLogs,name);CHECK(end>=start);return end-start;};
        nativeProfile={{"runCalls",delta("runCalls")},{"runNanoseconds",delta("runNs")},
                       {"admissionNanoseconds",delta("admissionNs")},{"zeroUnitRuns",delta("zeroUnitRuns")},
                       {"nativeRetries",delta("nativeRetries")},{"guestCycles",delta("guestCycles")},
                       {"guestInstructions",delta("guestInstructions")},
                       {"windowedBatches",delta("windowedBatches")},{"windowedCycles",delta("windowedCycles")},
                       {"windowAttempts",delta("windowAttempts")},{"windowRefusals",delta("windowRefusals")},
                       {"windowEventCaps",delta("windowEventCaps")},{"windowRunUntilCaps",delta("windowRunUntilCaps")},
                       {"windowStepCaps",delta("windowStepCaps")},{"windowPacingCaps",delta("windowPacingCaps")},
                       {"windowExactCaps",delta("windowExactCaps")},{"windowConsumerCaps",delta("windowConsumerCaps")},
                       {"windowProducerCaps",delta("windowProducerCaps")},{"windowQuietEventCaps",delta("windowQuietEventCaps")}};
        nativeProfile["windowEventTimers"]=delta("windowEventTimers");
        nativeProfile["windowEventCallbacks"]=delta("windowEventCallbacks");
        nativeProfile["windowHardEvents"]=delta("windowHardEvents");
        nativeProfile["windowSoftEvents"]=delta("windowSoftEvents");
        nativeProfile["windowAfterSettledEvents"]=delta("windowAfterSettledEvents");
        nativeProfile["scheduledCommits"]=delta("scheduledCommits");
        nativeProfile["mmioReadCommits"]=delta("mmioReadCommits");
        nativeProfile["mmioWriteCommits"]=delta("mmioWriteCommits");
        nativeProfile["afterAdvanceCommits"]=delta("afterAdvanceCommits");
        nativeProfile["stagedWriteCommits"]=delta("stagedWriteCommits");
        nativeProfile["lastWindowEventComponent"]=metric(mcuLogs,"lastWindowEventComponent");
        nativeProfile["lastWindowCallbackComponent"]=metric(mcuLogs,"lastWindowCallbackComponent");
        CHECK(nativeProfile["runCalls"].get<uint64_t>()>0 && nativeProfile["runNanoseconds"].get<uint64_t>()>0);
    }
    if(snapshot){
        auto hex=[](const std::vector<uint8_t>& bytes){const char* digits="0123456789abcdef";std::string text; text.reserve(bytes.size()*2);
            for(auto byte:bytes){text+=digits[byte>>4];text+=digits[byte&15];}return text;};
        std::ofstream stream(std::filesystem::path(argv[11]),std::ios::binary);CHECK(stream);
        stream<<nlohmann::json{{"ramBase",0x20000000},{"ramBytes",ramSize},{"warmupNs",warmup},{"endNs",warmup+duration},
            {"warmRamHex",hex(warmRam)},{"endRamHex",hex(endRam)}}.dump()<<'\n';stream.close();CHECK(stream);
    }
    std::cout<<"checkedIrqBench="<<nlohmann::json{{"passed",true},{"backend",service?"checked-service":"checked-exclusive"},{"clockHz",16000000},{"irqHz",hz},
        {"warmupNs",warmup},{"measuredVirtualNs",duration},{"interrupts",after-before},{"wallSeconds",elapsed},{"hostCpuNs",hostCpu},
        {"achievedFactor",double(duration)/1e9/elapsed},{"requestedFactor",factor},{"ownerCpu",cpu},{"affinityRestored",restored},
        {"profileEnabled",profile},{"nativeProfile",nativeProfile},{"mcuLogs",mcuLogs},{"stateSnapshot",snapshot},{"shutdownCompleted",true},{"events",metrics.eventsProcessed},{"steps",metrics.timeSteps},{"settleIterations",metrics.settleIterations},
        {"settleNs",metrics.settleNanoseconds},{"pacingSleepNs",metrics.pacingSleepNanoseconds}}.dump()<<'\n';return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
