// SPDX-License-Identifier: GPL-3.0-or-later
#define wmain input_domain_unused_main
#include "core_checked_causal_inputs.cpp"
#undef wmain

int wmain(int argc,wchar_t** argv) {
    CHECK(argc==5);const uint64_t hz=std::wcstoull(argv[3],nullptr,10);const std::wstring mode=argv[4];
    CHECK(mode==L"closed" || mode==L"change" || mode==L"unknown" || mode==L"stale" || mode==L"missing");
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> chip((std::istreambuf_iterator<char>(input)),{});CHECK(!chip.empty());
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    put(*flash,0,0x2001f000);put(*flash,4,0x101);
    const uint8_t loop[]={0,0x20,4,0x49,0x0b,0x6c,1,0x30,0xc0,0x18,8,0x60,0xfa,0xe7};
    std::memcpy(flash->data()+0x100,loop,sizeof(loop));put(*flash,0x114,0x20000000);
    CheckedCpuSession cpu(argv[1],"cortex-m4f",chip,{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{CHECK(false);return 0;},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){CHECK(false);}});
    CHECK(!cpu.start() && cpu.supportsCheckpoint());
    CHECK(!cpu.map(0,flash,5) && !cpu.map(0x20000000,ram,3) && !cpu.reset(LQ_RESET_POWER));
    LqCpuClockState clock{};CHECK(!cpu.setFrequency(hz,clock));run(cpu,2);
    auto registers=[&]{std::array<uint64_t,17> values{};for(unsigned i=0;i<16;++i)values[i]=reg(cpu,i);values[16]=reg(cpu,25);return values;}; // ARM xPSR debug register
    const auto saved=*ram;const auto savedRegisters=registers();
    LqCpuCheckpointState origin{};CHECK(!cpu.checkpoint(origin));
    using Domain=lasecsimul::simulation::InputDomain;using Kind=Domain::Kind;
    Scheduler scheduler(1,[]{return false;});
    auto native=scheduler.registerInputProducer(Kind::NativeCpu),memory=scheduler.registerInputProducer(Kind::BorrowedMemory),
         settle=scheduler.registerInputProducer(Kind::Settle);
    // Controlled fixture: one exclusive CPU, private mapped storage, no active
    // SysTick or external device. Every observer uses the accepted-state gate.
    // This declaration is not a capability inferred for an arbitrary board.
    unsigned restores=0,privateRuns=0,acceptedWrites=0;LqCpuCheckpointState opened{};
    std::thread writer;std::atomic<bool> ready=false,invalidated=false;
    auto quiet=Scheduler::makeTimer([]{});scheduler.setTimer(quiet,8000,LockstepSync::Quiet,1);
    auto probe=Scheduler::makeSettledTimer([&]{
        CHECK(native.publish(1000,21000) && memory.publish(1000,15000) && settle.publish(1000,17000));
        if(mode==L"unknown")CHECK(memory.invalidate());
        if(mode==L"stale")CHECK(memory.publish(999,15000));
        if(mode==L"missing")memory.close();
        const auto token=scheduler.guardSpeculation([&]{
            if(opened.token){LqCpuCheckpointResolution abort{sizeof(abort),0,opened.generation,opened.token,0};LqCpuCheckpointState state{};
                CHECK(!cpu.resolveCheckpoint(abort,state));CHECK(*ram==saved && registers()==savedRegisters);++restores;}
        },[&]{CHECK(cpu.requestExit());});
        auto poll=scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);
        const auto window=scheduler.speculationInputWindow(token,25000);
        const bool denied=mode==L"unknown" || mode==L"stale" || mode==L"missing";
        CHECK(window.inputs.closed==!denied);
        if(denied){CHECK(window.inputs.deadlineNs==1000);return;}
        CHECK(window.inputs.deadlineNs==8000 && !poll.cancelled());
        LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,origin.generation,ram->size(),0,0};
        CHECK(!cpu.beginCheckpointPrefix(config,opened));CHECK(opened.maximum_cycles>=16);
        run(cpu,16);++privateRuns;CHECK(*ram!=saved);
        CHECK(16000000000ULL/hz+1000<window.inputs.deadlineNs);
        if(mode==L"change"){
            writer=std::thread([&]{
                while(!ready.load(std::memory_order_acquire))std::this_thread::yield();
                CHECK(memory.invalidate());invalidated.store(true,std::memory_order_release);
                scheduler.synchronized([&]{CHECK(*ram==saved);(*ram)[120000]=0x55;++acceptedWrites;CHECK(memory.publish(1000,15000));});
            });
            ready.store(true,std::memory_order_release);
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            while(!invalidated.load(std::memory_order_acquire)){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::yield();}
            CHECK(poll.cancelled());const auto changed=scheduler.speculationInputWindow(token,25000);
            CHECK(!changed.inputs.closed && (changed.frontier.changes&Scheduler::SpeculationInputsChanged));
        }else CHECK(scheduler.speculationInputWindow(token,25000).inputs.closed);
        CHECK(scheduler.nowNs()==1000); // no future Core acceptance
        // Automatic rollback is mandatory even for a closed declared domain.
    });
    scheduler.setTimer(probe,1000,LockstepSync::Soft,1);scheduler.runUntil(1000);
    if(writer.joinable())writer.join();
    const bool denied=mode==L"unknown" || mode==L"stale" || mode==L"missing";
    CHECK(privateRuns==(denied?0u:1u) && restores==privateRuns);
    auto expected=saved;if(mode==L"change")expected[120000]=0x55;
    CHECK(*ram==expected && registers()==savedRegisters && acceptedWrites==(mode==L"change"?1u:0u));
    LqCpuCheckpointState final{};CHECK(!cpu.checkpoint(final));CHECK(!final.token && final.current_cycles==origin.current_cycles);
    CHECK(final.own.now_ps==origin.own.now_ps && final.own.phase==origin.own.phase && final.own.denominator==origin.own.denominator &&
          final.own.period_num==origin.own.period_num && final.own.frequency_hz==origin.own.frequency_hz);
    for(unsigned attempt=0;;++attempt){const int status=cpu.close();if(!status)break;
        CHECK(attempt<1000 && (status==-EAGAIN || status==-EBUSY));std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    std::printf("Native input domain passed: hz=%llu RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0 privateRuns=%u acceptedWrites=%u\n",
        (unsigned long long)hz,privateRuns,acceptedWrites);
    return 0;
}
