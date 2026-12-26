/* Promote native checkpoint state at an already accepted Core instant.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define wmain accepted_commit_unused_main
#include "core_checked_causal_inputs.cpp"
#undef wmain

int wmain(int argc,wchar_t** argv) {
    CHECK(argc==5);const uint64_t hz=std::wcstoull(argv[3],nullptr,10);const std::wstring mode=argv[4];
    CHECK(mode==L"commit" || mode==L"reject" || mode==L"throw");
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
    auto registers=[&]{std::array<uint64_t,16> values{};for(unsigned i=0;i<16;++i)values[i]=reg(cpu,i);return values;};
    const auto saved=*ram;const auto savedRegisters=registers();
    LqCpuCheckpointState origin{};CHECK(!cpu.checkpoint(origin));
    LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,origin.generation,ram->size(),0,0};
    LqCpuCheckpointState reference{};CHECK(!cpu.beginCheckpoint(config,reference));run(cpu,1024);
    const auto expected=*ram;const auto expectedRegisters=registers();
    LqCpuCheckpointState expectedTime{};CHECK(!cpu.checkpoint(expectedTime));
    LqCpuCheckpointResolution resolution{sizeof(resolution),0,reference.generation,reference.token,0};LqCpuCheckpointState restored{};
    CHECK(!cpu.resolveCheckpoint(resolution,restored));CHECK(*ram==saved && registers()==savedRegisters);
    CHECK(expectedTime.own.now_ps>=0);
    const uint64_t acceptedNs=(static_cast<uint64_t>(expectedTime.own.now_ps)+999)/1000;
    Scheduler scheduler(1,[]{return false;});unsigned restores=0,commits=0;LqCpuCheckpointState opened{};
    auto probe=Scheduler::makeSettledTimer([&] {
        const auto token=scheduler.guardSpeculation([&] {
            LqCpuCheckpointResolution abort{sizeof(abort),0,opened.generation,opened.token,0};LqCpuCheckpointState state{};
            CHECK(!cpu.resolveCheckpoint(abort,state));CHECK(*ram==saved && registers()==savedRegisters);++restores;
        });
        auto poll=scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);
        config.generation=restored.generation;CHECK(!cpu.beginCheckpoint(config,opened));run(cpu,1024);
        LqCpuCheckpointState current{};CHECK(!cpu.checkpoint(current));
        CHECK(current.own.now_ps==expectedTime.own.now_ps && current.current_cycles==expectedTime.current_cycles);
        CHECK(current.own.now_ps>=0);
        const auto nativePs=static_cast<uint64_t>(current.own.now_ps);
        CHECK(nativePs<=acceptedNs*1000 && acceptedNs*1000-nativePs<1000);
        bool rejected=false;
        try {
            const bool accepted=scheduler.commitSpeculationAt(token,acceptedNs,[&] {
                ++commits;
                if(mode==L"reject")return false;
                if(mode==L"throw")throw std::runtime_error("participant failed before commit");
                LqCpuCheckpointResolution commit{sizeof(commit),1,opened.generation,opened.token,0};LqCpuCheckpointState state{};
                CHECK(!cpu.resolveCheckpoint(commit,state));CHECK(!state.token);return true;
            });
            CHECK(accepted==(mode==L"commit"));rejected=!accepted;
        } catch(const std::runtime_error&) {CHECK(mode==L"throw");rejected=true;}
        CHECK(poll.cancelled() && scheduler.nowNs()==acceptedNs);
        if(rejected)scheduler.rollbackSpeculation(token);
        else scheduler.synchronized([&]{CHECK(*ram==expected && registers()==expectedRegisters);});
    });
    scheduler.setTimer(probe,acceptedNs,LockstepSync::Soft,1);scheduler.runUntil(acceptedNs);
    CHECK(commits==1 && restores==(mode==L"commit"?0u:1u));
    if(mode!=L"commit")run(cpu,1024);
    LqCpuCheckpointState final{};CHECK(!cpu.checkpoint(final));CHECK(!final.token);
    CHECK(*ram==expected && registers()==expectedRegisters && final.current_cycles==expectedTime.current_cycles);
    CHECK(final.own.now_ps==expectedTime.own.now_ps && final.own.phase==expectedTime.own.phase);
    for(unsigned attempt=0;;++attempt) {
        const int status=cpu.close();if(!status)break;
        CHECK(attempt<1000 && (status==-EAGAIN || status==-EBUSY));std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::printf("Native accepted commit passed: hz=%llu RAM=128KiB registers=16 exactClock=1 futureTimeAccepted=0\n",
        (unsigned long long)hz);
    return 0;
}
