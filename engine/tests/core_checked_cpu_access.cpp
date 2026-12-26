// SPDX-License-Identifier: GPL-3.0-or-later
#define wmain cpu_access_unused_main
#include "core_checked_causal_inputs.cpp"
#undef wmain
using lasecsimul::simulation::AcceptedAccessPermit;

template<class T> static T sentinel(){T result;std::memset(&result,0xa5,sizeof(result));return result;}
template<class T> static bool unchanged(const T& value){auto expected=sentinel<T>();return !std::memcmp(&value,&expected,sizeof(value));}

int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==5);const auto hz=std::wcstoull(argv[3],nullptr,10);const std::wstring mode=argv[4];
    CHECK(mode==L"guard" || mode==L"restore-fail" || mode==L"reentrant");
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> chip((std::istreambuf_iterator<char>(input)),{});CHECK(!chip.empty());
    Scheduler scheduler(1,[]{return false;});const auto view=scheduler.acceptedAccessView();
    auto producer=scheduler.registerInputProducer(lasecsimul::simulation::InputDomain::Kind::NativeCpu);
    unsigned reentrant=0;CheckedCpuSession* cached=nullptr;
    auto callback=[&]{
        // A real accepted MMIO callback reserves only access metadata. No
        // CPU/RAM changes occur between reservation and its immediate abort.
        AcceptedAccessPermit authority;
        auto token=scheduler.guardSpeculation([&]{CHECK(authority.allows(view));});
        auto poll=scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);
        authority=scheduler.speculationAccessPermit(token);
        uint64_t value=123;unsigned bits=77;CHECK(cached && cached->getReg(0,value,bits)==-EAGAIN && value==123 && bits==77);
        CHECK(poll.cancelled());scheduler.rollbackSpeculation(token);CHECK(!authority.allows(view));++reentrant;
    };
    CheckedCpuSession cpu(argv[1],"cortex-m4f",chip,{
        [&](uint32_t,unsigned,uint64_t,LqMmioResult& out)->uint32_t{callback();out.exit=true;return 7;},
        [&](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult& out){callback();out.exit=true;}});cached=&cpu;
    CHECK(!cpu.setAcceptedAccessGuard(view,[&]{return producer.invalidate();}));
    CHECK(cpu.setAcceptedAccessGuard(view,[&]{return producer.invalidate();})==-EPERM);
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    put(*flash,0,0x2001f000);put(*flash,4,0x101);
    const uint8_t loop[]={0,0x20,4,0x49,0x0b,0x6c,1,0x30,0xc0,0x18,8,0x60,0xfa,0xe7};
    std::memcpy(flash->data()+0x100,loop,sizeof(loop));put(*flash,0x114,0x20000000);
    CHECK(!cpu.start() && !cpu.map(0,flash,5) && !cpu.map(0x20000000,ram,3));
    CHECK(!cpu.mapMmio(0x40000000,4096,3) && !cpu.reset(LQ_RESET_POWER));
    LqCpuClockState clock{};CHECK(!cpu.setFrequency(hz,clock));run(cpu,2);
    auto registers=[&](const AcceptedAccessPermit* permit=nullptr){std::array<uint64_t,17> values{};
        for(unsigned i=0;i<17;++i){unsigned bits=0;CHECK(!cpu.getReg(i==16?25:i,values[i],bits,permit) && bits==32);}return values;};
    const auto saved=*ram;const auto savedRegisters=registers();LqCpuCheckpointState origin{},opened{};CHECK(!cpu.checkpoint(origin));
    AcceptedAccessPermit permit;unsigned restores=0,denied=0;uint64_t token=0;
    auto refuse=[&]{
        auto runResult=sentinel<LqCpuCheckedRun>();auto idle=sentinel<LqCpuIdleResult>();auto idleState=sentinel<LqCpuIdleState>();
        auto clockState=sentinel<LqCpuClockState>();auto state=sentinel<LqCpuCheckpointState>();
        auto io=sentinel<LqCpuIoAdmissionState>();auto step=sentinel<LqCpuStepPlan>();
        LqCpuIoAdmissionConfig ioConfig{};LqCpuCheckpointConfig config{};LqCpuCheckpointResolution resolution{};
        uint64_t value=123;unsigned bits=77;uint32_t line=99;size_t needed=55;std::array<uint8_t,32> bytes{};bytes.fill(0xa5);
        auto no=[&](int result){CHECK(result==-EAGAIN);++denied;};
        no(cached->run(16,runResult));no(cpu.idle(16,idle));no(cpu.queryIdle(idleState));
        no(cpu.clock(clockState));no(cpu.setFrequency(hz*2,clockState));no(cpu.setIrq(0,true));
        no(cpu.cycles(value));no(cpu.getReg(0,value,bits));no(cpu.setReg(0,0xfeed));
        no(cpu.debugAccess(0x20000000,bytes.data(),bytes.size(),false));
        no(cpu.debugAccess(0x20000000,bytes.data(),bytes.size(),true,&permit));
        no(cpu.breakpoint(0x101,true));no(cpu.watchpoint(0x20000000,4,3,true));no(cpu.invalidate(0,4096));
        no(cpu.save(bytes.data(),bytes.size(),needed));no(cpu.load(bytes.data(),bytes.size()));
        no(cpu.map(0x30000000,ram,3));no(cpu.mapMmio(0x50000000,4096,3));no(cpu.reset(LQ_RESET_POWER));
        no(cpu.ioAdmission(io));no(cpu.configureIoAdmission(ioConfig,io));no(cpu.checkpoint(state));
        no(cpu.beginCheckpoint(config,state));no(cpu.resolveCheckpoint(resolution,state));
        no(cpu.beginCheckpointPrefix(config,state));no(cpu.commitCheckpointPrefix(resolution,state));
        no(cpu.beginStep(step));no(cpu.finishStep(0,runResult));no(cpu.cancelStep(0));no(cpu.completedStepIrq(0,line));no(cpu.close());
        bool failed=false;try{(void)cpu.takeCallbackFailure();}catch(const std::logic_error&){failed=true;}CHECK(failed);++denied;
        CHECK(unchanged(runResult) && unchanged(idle) && unchanged(idleState) && unchanged(clockState));
        CHECK(unchanged(state) && unchanged(io) && unchanged(step) && value==123 && bits==77 && needed==55 && line==99);
        CHECK(std::all_of(bytes.begin(),bytes.end(),[](uint8_t byte){return byte==0xa5;}));
    };
    auto event=Scheduler::makeSettledTimer([&]{
        token=scheduler.guardSpeculation([&]{
            ++restores;CHECK(permit.allows(view) && !view.available());
            if(mode==L"restore-fail" && restores==1)throw std::runtime_error("injected restoration failure");
            LqCpuCheckpointResolution abort{sizeof(abort),0,opened.generation,opened.token,0};LqCpuCheckpointState state{};
            CHECK(!cpu.resolveCheckpoint(abort,state,&permit));
            CHECK(*ram==saved && registers(&permit)==savedRegisters);
        });auto poll=scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);permit=scheduler.speculationAccessPermit(token);
        LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,origin.generation,ram->size(),0,0};
        CHECK(!cpu.beginCheckpointPrefix(config,opened,&permit));
        uint64_t left=16;unsigned stalls=0;while(left){LqCpuCheckedRun result{};CHECK(!cpu.run(left,result,&permit) && !result.time_status && result.result.cycles<=left);
            left-=result.result.cycles;if(!result.result.cycles)CHECK(++stalls<64);}
        CHECK(*ram!=saved);
        auto privateRegisters=registers(&permit);refuse();CHECK(registers(&permit)==privateRegisters);
        CHECK(poll.cancelled() && permit.allows(view) && scheduler.nowNs()==1000);
        bool foreignAllowed=true;std::thread foreign([&]{foreignAllowed=permit.allows(view);uint64_t value=123;CHECK(cpu.cycles(value,&permit)==-EPERM && value==123);});foreign.join();CHECK(!foreignAllowed);
    });scheduler.setTimer(event,1000,LockstepSync::Soft,1);
    bool failed=false;try{scheduler.runUntil(1000);}catch(const std::runtime_error&){failed=true;}
    CHECK(failed==(mode==L"restore-fail"));if(failed){refuse();scheduler.rollbackSpeculation(token);}
    CHECK(view.available() && !permit.allows(view) && *ram==saved && registers()==savedRegisters);
    LqCpuCheckpointState final{};CHECK(!cpu.checkpoint(final) && !final.token && final.current_cycles==origin.current_cycles);
    CHECK(final.own.now_ps==origin.own.now_ps && final.own.phase==origin.own.phase && final.own.denominator==origin.own.denominator && final.own.period_num==origin.own.period_num && final.own.frequency_hz==origin.own.frequency_hz);
    uint64_t value=123;CHECK(cpu.cycles(value,&permit)==-EAGAIN && value==123);
    CHECK(!cpu.setReg(0,0x12345678) && reg(cpu,0)==0x12345678);
    if(mode==L"reentrant"){
        CHECK(!cpu.setReg(1,0x40000000));
        auto mmio=Scheduler::makeSettledTimer([&]{LqCpuCheckedRun result{};CHECK(!cpu.run(1,result) && result.result.cycles==1);});
        scheduler.setTimer(mmio,1000,LockstepSync::Soft,2);scheduler.runUntil(1000);CHECK(reentrant==1 && view.available());
    }
    for(unsigned attempt=0;;++attempt){const int status=cpu.close();if(!status)break;CHECK(attempt<1000 && (status==-EAGAIN || status==-EBUSY));std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    std::printf("Native CPU access passed: hz=%llu RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0 denied=%u restoreAttempts=%u reentrant=%u\n",(unsigned long long)hz,denied,restores,reentrant);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
