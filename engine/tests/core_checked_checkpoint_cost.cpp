/* Synthetic RAM-loop cost, not a firmware/IRQ throughput qualification.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define wmain checkpoint_cost_unused_main
#include "core_checked_causal_inputs.cpp"
#undef wmain
#include <chrono>
#include <string>

struct CostCounters {
    uint64_t blocks=0,runs=0,begins=0,commits=0,aborts=0;
};
struct CostPhase {uint64_t calls=0;int64_t nanoseconds=0;};
struct CostProbe {
    CostPhase& phase;bool enabled;std::chrono::steady_clock::time_point start{};
    CostProbe(CostPhase& value,bool active):phase(value),enabled(active) {
        if(enabled){++phase.calls;start=std::chrono::steady_clock::now();}
    }
    ~CostProbe(){if(enabled)phase.nanoseconds+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();}
};
static bool sameClock(const LqCpuClockState& a,const LqCpuClockState& b) {
    return a.now_ps==b.now_ps && a.period_num==b.period_num && a.denominator==b.denominator &&
        a.phase==b.phase && a.frequency_hz==b.frequency_hz;
}
static uint64_t processCpuNs() {
    FILETIME created,exited,kernel,user;CHECK(GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user));
    auto value=[](FILETIME f){return (uint64_t(f.dwHighDateTime)<<32)|f.dwLowDateTime;};
    return (value(kernel)+value(user))*100;
}
static void printClock(std::ostream& out,const LqCpuClockState& value) {
    out<<"{\"nowPs\":"<<value.now_ps<<",\"periodNum\":"<<value.period_num<<",\"denominator\":"<<value.denominator
       <<",\"phase\":"<<value.phase<<",\"frequencyHz\":"<<value.frequency_hz<<'}';
}

int wmain(int argc,wchar_t** argv) {
    CHECK(argc==11 || argc==12);
    const uint64_t hz=std::wcstoull(argv[3],nullptr,10);const std::wstring mode=argv[4];
    const uint64_t quantum=std::wcstoull(argv[5],nullptr,10),units=std::wcstoull(argv[6],nullptr,10);
    const uint64_t warmup=std::wcstoull(argv[7],nullptr,10),ownerCpu=std::wcstoull(argv[8],nullptr,10);
    const std::filesystem::path stateFile=argv[9],ramFile=argv[10];const std::wstring control=argc==12?argv[11]:L"none";
    CHECK(mode==L"single" || mode==L"batch" || mode==L"commit" || mode==L"prefix" || mode==L"replay" || mode==L"core");
    CHECK(control==L"none" || control==L"ram" || control==L"xpsr" || control==L"clock" || control==L"missing" || control==L"profile");
    const bool profiling=control==L"profile";
    CHECK(hz>=1000000 && hz<=200000000 && quantum && quantum<=1024 && units>=1024 && units<=1048576);
    CHECK(warmup>=1024 && warmup<=1048576 && ownerCpu<sizeof(DWORD_PTR)*8 && (mode!=L"single" || quantum==1));
    GROUP_AFFINITY previousAffinity{};CHECK(GetThreadGroupAffinity(GetCurrentThread(),&previousAffinity));
    const DWORD_PTR oldAffinity=SetThreadAffinityMask(GetCurrentThread(),DWORD_PTR(1)<<ownerCpu);CHECK(oldAffinity);
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> chip((std::istreambuf_iterator<char>(input)),{});CHECK(!chip.empty());
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    put(*flash,0,0x2001f000);put(*flash,4,0x101);
    const uint8_t loop[]={0,0x20,4,0x49,0x0b,0x6c,1,0x30,0xc0,0x18,8,0x60,0xfa,0xe7};
    std::memcpy(flash->data()+0x100,loop,sizeof(loop));put(*flash,0x114,0x20000000);put(*ram,64,5);
    CheckedCpuSession cpu(argv[1],"cortex-m4f",chip,{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{CHECK(false);return 0;},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){CHECK(false);}});
    CHECK(!cpu.start() && cpu.supportsCheckpoint() && cpu.supportsCheckpointPrefix());
    CHECK(!cpu.map(0,flash,5) && !cpu.map(0x20000000,ram,3) && !cpu.reset(LQ_RESET_POWER));
    LqCpuClockState position{};CHECK(!cpu.setFrequency(hz,position));run(cpu,2);
    LqCpuCheckpointState initial{};CHECK(!cpu.checkpoint(initial));
    const uint64_t generation=initial.generation;
    const bool checkpointed=mode==L"commit" || mode==L"prefix" || mode==L"replay" || mode==L"core";
    const bool prefix=mode==L"prefix" || mode==L"core",replay=mode==L"replay",core=mode==L"core";
    CostCounters counters;std::array<CostPhase,4> phases{};
    auto execute=[&](uint64_t count) {
        unsigned stalls=0;
        while(count) {
            CostProbe probe(phases[1],profiling);
            LqCpuCheckedRun result{};++counters.runs;CHECK(!cpu.run(count,result) && !result.time_status && result.has_stop);
            CHECK(result.result.cycles<=count && result.result.instructions==result.result.cycles);
            count-=result.result.cycles;if(!result.result.cycles)CHECK(++stalls<64);
        }
    };
    auto begin=[&](LqCpuCheckpointState& opened) {
        CostProbe probe(phases[0],profiling);
        LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,generation,ram->size(),0,0};
        ++counters.begins;CHECK(!(prefix?cpu.beginCheckpointPrefix(config,opened):cpu.beginCheckpoint(config,opened)));
    };
    auto resolve=[&](const LqCpuCheckpointState& opened,bool commit) {
        CostProbe probe(phases[2],profiling);
        LqCpuCheckpointResolution resolution{sizeof(resolution),commit?1u:0u,opened.generation,opened.token,0};
        LqCpuCheckpointState state{};
        CHECK(!((prefix && commit)?cpu.commitCheckpointPrefix(resolution,state):cpu.resolveCheckpoint(resolution,state)));
        CHECK(!state.token);if(commit)++counters.commits;else ++counters.aborts;
    };
    Scheduler scheduler(1,[]{return false;});uint64_t count=0,target=0,timerVersion=0;LqCpuCheckpointState opened{};
    auto timer=Scheduler::makeSettledTimer([&] {
        const auto token=scheduler.guardSpeculation([&]{resolve(opened,false);});
        auto poll=scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);begin(opened);execute(count);
        {CostProbe probe(phases[3],profiling);
         CHECK(scheduler.commitSpeculationAt(token,target,[&]{resolve(opened,true);return true;}));}
        CHECK(poll.cancelled());
    });
    auto apply=[&](uint64_t total) {
        while(total) {
            count=std::min(total,quantum);++counters.blocks;
            if(core) {
                CHECK(position.denominator && position.phase<position.denominator && position.now_ps>=0);
                const uint64_t fraction=position.phase+count*position.period_num;
                position.now_ps+=static_cast<int64_t>(fraction/position.denominator);position.phase=fraction%position.denominator;
                target=(static_cast<uint64_t>(position.now_ps)+999)/1000;
                scheduler.setTimer(timer,target,LockstepSync::Soft,++timerVersion);scheduler.runUntil(target);
            } else {
                if(checkpointed)begin(opened);execute(count);
                if(checkpointed)resolve(opened,!replay);
                if(replay)execute(count);
            }
            total-=count;
        }
    };
    CHECK(!cpu.clock(position));apply(warmup);
    LqCpuClockState startClock{};CHECK(!cpu.clock(startClock));if(core)CHECK(sameClock(startClock,position));
    std::array<uint64_t,17> startRegs{};for(unsigned i=0;i<17;++i)startRegs[i]=reg(cpu,i==16?25:i);
    const auto startRam=*ram;
    uint64_t startCycles=0;CHECK(!cpu.cycles(startCycles));counters={};phases={};
    const uint64_t requested=control==L"missing"?units-1:units;
    const uint64_t cpuBefore=processCpuNs();const auto before=std::chrono::steady_clock::now();
    apply(requested);
    const auto wallNs=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-before).count();
    const uint64_t cpuElapsed=processCpuNs()-cpuBefore;
    LqCpuClockState endClock{};CHECK(!cpu.clock(endClock));if(core)CHECK(sameClock(endClock,position));
    uint64_t endCycles=0;CHECK(!cpu.cycles(endCycles) && endCycles-startCycles==requested);
    std::array<uint64_t,17> endRegs{};for(unsigned i=0;i<17;++i)endRegs[i]=reg(cpu,i==16?25:i);
    auto resultRam=*ram;if(control==L"ram")resultRam.back()^=1;
    if(control==L"xpsr")endRegs.back()^=0x20000000;
    if(control==L"clock")++endClock.denominator;
    CHECK(SetThreadAffinityMask(GetCurrentThread(),oldAffinity));
    GROUP_AFFINITY restored{};CHECK(GetThreadGroupAffinity(GetCurrentThread(),&restored));
    CHECK(restored.Mask==previousAffinity.Mask && restored.Group==previousAffinity.Group);
    for(unsigned retry=0;;++retry) {
        const int status=cpu.close();if(!status)break;
        CHECK(retry<1000 && (status==-EAGAIN || status==-EBUSY));std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::ofstream memory(ramFile,std::ios::binary);
    memory.write(reinterpret_cast<const char*>(startRam.data()),static_cast<std::streamsize>(startRam.size()));
    memory.write(reinterpret_cast<const char*>(resultRam.data()),static_cast<std::streamsize>(resultRam.size()));memory.close();CHECK(memory);
    std::ofstream out(stateFile,std::ios::binary);CHECK(out);
    out<<"{\"wallNs\":"<<wallNs<<",\"processCpuNs\":"<<cpuElapsed<<",\"units\":"<<requested
       <<",\"quantum\":"<<quantum<<",\"warmup\":"<<warmup<<",\"startCycles\":"<<startCycles<<",\"endCycles\":"<<endCycles
       <<",\"ramBytes\":"<<resultRam.size()<<",\"ramSnapshots\":2,\"blocks\":"<<counters.blocks<<",\"runs\":"<<counters.runs
       <<",\"begins\":"<<counters.begins<<",\"commits\":"<<counters.commits<<",\"aborts\":"<<counters.aborts
       <<",\"startClock\":";printClock(out,startClock);out<<",\"clock\":";printClock(out,endClock);
    out<<",\"startRegs\":[";for(unsigned i=0;i<17;++i){if(i)out<<',';out<<startRegs[i];}
    out<<"],\"regs\":[";for(unsigned i=0;i<17;++i){if(i)out<<',';out<<endRegs[i];}
    out<<"],\"affinityRestored\":true,\"closed\":true,\"mmioCalls\":0,\"profiled\":"<<(profiling?"true":"false")<<",\"phases\":[";
    for(unsigned i=0;i<phases.size();++i){if(i)out<<',';out<<"{\"calls\":"<<phases[i].calls<<",\"nanoseconds\":"<<phases[i].nanoseconds<<'}';}
    out<<"]}\n";out.close();CHECK(out);
    std::puts("Checkpoint cost window passed: RAM=128KiB registers=17 clockFields=5 affinityRestored=1 closed=1");return 0;
}
