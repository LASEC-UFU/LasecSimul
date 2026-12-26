// SPDX-License-Identifier: GPL-3.0-or-later
#define wmain command_inputs_unused_main
#include "core_checked_causal_inputs.cpp"
#undef wmain
#include "session/CommandQueue.hpp"
namespace lasecsimul::session {class SimulationSession {};}
using lasecsimul::session::CommandQueue;
using lasecsimul::simulation::AcceptedAccessPermit;
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==5);const auto hz=std::wcstoull(argv[3],nullptr,10);const std::wstring mode=argv[4];
    CHECK(mode==L"queued" || mode==L"direct" || mode==L"restore-fail");
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> chip((std::istreambuf_iterator<char>(input)),{});CHECK(!chip.empty());
    Scheduler scheduler(1,[]{return false;});const auto view=scheduler.acceptedAccessView();
    using K=lasecsimul::simulation::InputDomain::Kind;
    auto cpuInput=scheduler.registerInputProducer(K::NativeCpu),memoryInput=scheduler.registerInputProducer(K::BorrowedMemory),
        settleInput=scheduler.registerInputProducer(K::Settle);
    CommandQueue commands(2,scheduler.registerInputProducer(K::Commands),view);
    lasecsimul::session::SimulationSession model;
    scheduler.setCommandDrainCallback([]{});CHECK(commands.acceptEmpty(0));
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    put(*flash,0,0x2001f000);put(*flash,4,0x101);
    const uint8_t loop[]={0,0x20,4,0x49,0x0b,0x6c,1,0x30,0xc0,0x18,8,0x60,0xfa,0xe7};
    std::memcpy(flash->data()+0x100,loop,sizeof(loop));put(*flash,0x114,0x20000000);
    CheckedCpuSession cpu(argv[1],"cortex-m4f",chip,{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{CHECK(false);return 0;},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){CHECK(false);}});
    CHECK(!cpu.setAcceptedAccessGuard(view,[&]{return cpuInput.invalidate();}));
    CHECK(!cpu.start() && !cpu.map(0,flash,5) && !cpu.map(0x20000000,ram,3) && !cpu.reset(LQ_RESET_POWER));
    LqCpuClockState clock{};CHECK(!cpu.setFrequency(hz,clock));run(cpu,2);
    auto registers=[&](const AcceptedAccessPermit* permit=nullptr){std::array<uint64_t,17> result{};
        for(unsigned i=0;i<17;++i){unsigned bits=0;CHECK(!cpu.getReg(i==16?25:i,result[i],bits,permit) && bits==32);}return result;};
    const auto saved=*ram;const auto savedRegisters=registers();LqCpuCheckpointState origin{},opened{};CHECK(!cpu.checkpoint(origin));
    unsigned restores=0,applied=0,denied=0;uint64_t token=0;AcceptedAccessPermit permit;
    auto mutation=[&](lasecsimul::session::SimulationSession&){CHECK(memoryInput.invalidate());(*ram)[120000]=0x55;++applied;};
    auto refuse=[&]{bool failed=false;try{auto application=commands.beginDirect();mutation(model);}
        catch(const std::logic_error&){failed=true;}CHECK(failed);++denied;};
    auto event=Scheduler::makeSettledTimer([&]{
        CHECK(cpuInput.publish(1000,2000) && memoryInput.publish(1000,2000) && settleInput.publish(1000,2000));
        token=scheduler.guardSpeculation([&]{++restores;CHECK(!view.available());
            if(mode==L"restore-fail" && restores==1)throw std::runtime_error("injected command restore failure");
            LqCpuCheckpointResolution abort{sizeof(abort),0,opened.generation,opened.token,0};LqCpuCheckpointState state{};
            CHECK(!cpu.resolveCheckpoint(abort,state,&permit) && *ram==saved && registers(&permit)==savedRegisters);
        });auto poll=scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);permit=scheduler.speculationAccessPermit(token);
        const auto window=scheduler.speculationInputWindow(token,2000);
        if(!window.inputs.closed)std::fprintf(stderr,"command window missing=%u unknown=%zu stale=%zu deadline=%llu changes=%u\n",window.inputs.missingKinds,window.inputs.unknown,window.inputs.stale,(unsigned long long)window.inputs.deadlineNs,window.frontier.changes);
        CHECK(window.inputs.closed);
        LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,origin.generation,ram->size(),0,0};
        CHECK(!cpu.beginCheckpointPrefix(config,opened,&permit));
        uint64_t left=16;unsigned stalls=0;while(left){LqCpuCheckedRun result{};
            CHECK(!cpu.run(left,result,&permit) && result.result.cycles<=left && !result.time_status);
            left-=result.result.cycles;if(!result.result.cycles)CHECK(++stalls<64);
        }CHECK(*ram!=saved);
        if(mode!=L"direct"){
            std::thread sender([&]{CHECK(commands.push(mutation)==CommandQueue::PushResult::First);});sender.join();
            bool failed=false;try{(void)commands.takeForApplication();}catch(const std::logic_error&){failed=true;}CHECK(failed);++denied;
        }else refuse();
        CHECK(!applied && (*ram)[120000]==0 && poll.cancelled() && scheduler.nowNs()==1000);
        CHECK(!scheduler.speculationInputWindow(token,2000).inputs.closed);
    });scheduler.setTimer(event,1000,LockstepSync::Soft,1);
    bool failed=false;try{scheduler.runUntil(1000);}catch(const std::runtime_error&){failed=true;}
    CHECK(failed==(mode==L"restore-fail"));if(failed){refuse();CHECK(!view.available());scheduler.rollbackSpeculation(token);}
    CHECK(view.available() && *ram==saved && registers()==savedRegisters && !applied);
    LqCpuCheckpointState final{};CHECK(!cpu.checkpoint(final) && !final.token && final.current_cycles==origin.current_cycles);
    CHECK(final.own.now_ps==origin.own.now_ps && final.own.phase==origin.own.phase && final.own.denominator==origin.own.denominator && final.own.period_num==origin.own.period_num && final.own.frequency_hz==origin.own.frequency_hz);
    if(mode==L"direct"){auto application=commands.beginDirect();mutation(model);CHECK(application.acceptedAt(1000));}
    else {auto application=commands.takeForApplication();for(auto& command:application.commands()){application.checkAccepted();command(model);}CHECK(application.acceptedAt(1000));}
    auto expected=saved;expected[120000]=0x55;CHECK(*ram==expected && registers()==savedRegisters && applied==1 && !commands.hasPending());
    for(unsigned attempt=0;;++attempt){const int status=cpu.close();if(!status)break;CHECK(attempt<1000 && (status==-EAGAIN || status==-EBUSY));std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    std::printf("Native command input passed: hz=%llu RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0 acceptedWrites=1 denied=%u restoreAttempts=%u\n",(unsigned long long)hz,denied,restores);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
