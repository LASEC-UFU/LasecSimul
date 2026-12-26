/* Native future RAM must remain hidden behind the accepted-state lock gate.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define wmain causal_inputs_unused_main
#include "core_checked_causal_inputs.cpp"
#undef wmain
int wmain(int argc,wchar_t** argv){
    CHECK(argc==5);const uint64_t hz=std::wcstoull(argv[3],nullptr,10);const std::wstring mode=argv[4];
    CHECK(mode==L"reader" || mode==L"writer" || mode==L"try" || mode==L"failure" || mode==L"interrupt");
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);std::vector<uint8_t> chip((std::istreambuf_iterator<char>(input)),{});CHECK(!chip.empty());
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    put(*flash,0,0x2001f000);put(*flash,4,0x101);
    const uint8_t loop[]={0,0x20,4,0x49,0x0b,0x6c,1,0x30,0xc0,0x18,8,0x60,0xfa,0xe7};
    std::memcpy(flash->data()+0x100,loop,sizeof(loop));put(*flash,0x114,0x20000000);
    CheckedCpuSession cpu(argv[1],"cortex-m4f",chip,{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{CHECK(false);return 0;},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){CHECK(false);}});
    CHECK(!cpu.start() && cpu.supportsCheckpoint());
    CHECK(!cpu.map(0,flash,5)&&!cpu.map(0x20000000,ram,3)&&!cpu.reset(LQ_RESET_POWER));
    LqCpuClockState clock{};CHECK(!cpu.setFrequency(hz,clock));run(cpu,2);
    const auto registers=[&]{std::array<uint64_t,16> values{};for(unsigned i=0;i<16;++i)values[i]=reg(cpu,i);return values;};
    const auto savedRegisters=registers();put(*ram,64,mode==L"writer"?7:5);
    LqCpuCheckpointState reference{};CHECK(!cpu.checkpoint(reference));
    LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,reference.generation,ram->size(),0,0};
    CHECK(!cpu.beginCheckpoint(config,reference));run(cpu,1024);const auto expectedRam=*ram;const auto expectedRegisters=registers();
    LqCpuCheckpointState expectedTime{};CHECK(!cpu.checkpoint(expectedTime));
    LqCpuCheckpointResolution resolution{sizeof(resolution),0,reference.generation,reference.token,0};LqCpuCheckpointState restored{};
    CHECK(!cpu.resolveCheckpoint(resolution,restored));put(*ram,64,5);const auto saved=*ram;
    Scheduler scheduler(1,[]{return false;});std::thread accessor;std::atomic<bool> finished=false;bool rejected=false;
    unsigned callbacks=0,restores=0;uint64_t privateCycles=0;LqCpuCheckpointState opened{};
    std::atomic<bool> nativeCall=false;std::atomic<unsigned> interrupts=0;
    const auto requester=cpu.makeExitRequester();
    auto probe=Scheduler::makeSettledTimer([&]{
        std::function<void()> interrupt;
        if(mode==L"interrupt")interrupt=[&]{CHECK(nativeCall.load() && requester());++interrupts;};
        const auto token=scheduler.guardSpeculation([&]{
            if(mode==L"failure" && ++restores==1)throw std::runtime_error("retry native restore");
            if(mode!=L"failure")++restores;
            LqCpuCheckpointResolution abort{sizeof(abort),0,opened.generation,opened.token,0};LqCpuCheckpointState state{};
            CHECK(!cpu.resolveCheckpoint(abort,state));CHECK(*ram==saved && registers()==savedRegisters);
        },std::move(interrupt));
        auto poll=scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);
        config.generation=restored.generation;CHECK(!cpu.beginCheckpoint(config,opened));run(cpu,1024);
        CHECK(word(*ram,0)!=word(saved,0));LqCpuCheckpointState future{};CHECK(!cpu.checkpoint(future));privateCycles=future.current_cycles-opened.start_cycles;
        accessor=std::thread([&]{
            if(mode==L"interrupt"){
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
                while(!nativeCall.load()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::yield();}
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            try{
                if(mode==L"try")CHECK(!scheduler.trySynchronized([&]{++callbacks;return word(*ram,0);}));
                scheduler.synchronized([&]{++callbacks;CHECK(*ram==saved);if(mode==L"writer")put(*ram,64,7);});
            }catch(const std::runtime_error&){rejected=true;}
            finished.store(true,std::memory_order_release);
        });
        if(mode==L"interrupt"){
            constexpr uint64_t budget=64000000;uint64_t completed=0;unsigned stalls=0;
            nativeCall=true;
            while(!interrupts && completed<budget){
                LqCpuCheckedRun result{};CHECK(!cpu.run(budget-completed,result) && !result.time_status);
                CHECK(result.result.cycles<=budget-completed);completed+=result.result.cycles;
                if(!result.result.cycles)CHECK(++stalls<64);
            }
            nativeCall=false;
            CHECK(interrupts==1 && completed>0 && completed<budget);
            std::printf("accessNativePreemption cycles=%llu budget=%llu interrupts=1\n",
                (unsigned long long)completed,(unsigned long long)budget);
        }
        const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while(!poll.cancelled()){CHECK(std::chrono::steady_clock::now()<limit);std::this_thread::yield();}
        CHECK(scheduler.speculationFrontier(token,100).changes&Scheduler::SpeculationAccessRequested);
        CHECK(!finished.load(std::memory_order_acquire)&&!callbacks);
        if(mode==L"failure"){
            bool failed=false;try{scheduler.rollbackSpeculation(token);}catch(const std::runtime_error&){failed=true;}CHECK(failed);
            while(!finished.load(std::memory_order_acquire)){CHECK(std::chrono::steady_clock::now()<limit);std::this_thread::yield();}
            CHECK(rejected && !callbacks);
        }
        scheduler.rollbackSpeculation(token);
    });
    scheduler.setTimer(probe,0,LockstepSync::Soft,1);scheduler.runUntil(0);accessor.join();
    CHECK(restores==(mode==L"failure"?2u:1u) && rejected==(mode==L"failure") && callbacks==(mode==L"failure"?0u:1u));
    run(cpu,1024);LqCpuCheckpointState final{};CHECK(!cpu.checkpoint(final));
    CHECK(*ram==expectedRam && registers()==expectedRegisters && final.current_cycles==expectedTime.current_cycles);
    CHECK(final.own.now_ps==expectedTime.own.now_ps && final.own.phase==expectedTime.own.phase);
    for(unsigned i=0;;++i){const int status=cpu.close();if(!status)break;CHECK(i<1000&&(status==-EAGAIN||status==-EBUSY));std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    std::printf("Native access reservation passed: hz=%llu privateCycles=%llu RAM=128KiB registers=16 exactClock=1 MMIO=0\n",
        (unsigned long long)hz,(unsigned long long)privateCycles);return 0;
}
