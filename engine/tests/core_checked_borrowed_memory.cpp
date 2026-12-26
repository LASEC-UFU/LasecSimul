// SPDX-License-Identifier: GPL-3.0-or-later
#define wmain borrowed_memory_unused_main
#include "core_checked_causal_inputs.cpp"
#undef wmain
#include "mcu/lqemu/CheckedMemoryBus.hpp"
using lasecsimul::mcu::lqemu::CheckedMemoryBus;
using lasecsimul::mcu::lqemu::CheckedMemoryRegion;

int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==5);const auto hz=std::wcstoull(argv[3],nullptr,10);const std::wstring mode=argv[4];
    CHECK(mode==L"read" || mode==L"write" || mode==L"drain" || mode==L"preflight" || mode==L"restore-fail");
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);std::vector<uint8_t> chip((std::istreambuf_iterator<char>(input)),{});CHECK(!chip.empty());
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    put(*flash,0,0x2001f000);put(*flash,4,0x101);
    const uint8_t loop[]={0,0x20,4,0x49,0x0b,0x6c,1,0x30,0xc0,0x18,8,0x60,0xfa,0xe7};
    std::memcpy(flash->data()+0x100,loop,sizeof(loop));put(*flash,0x114,0x20000000);
    CheckedCpuSession cpu(argv[1],"cortex-m4f",chip,{
        [](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{CHECK(false);return 0;},
        [](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){CHECK(false);}});
    CHECK(!cpu.start() && !cpu.map(0,flash,5) && !cpu.map(0x20000000,ram,3) && !cpu.reset(LQ_RESET_POWER));
    LqCpuClockState clock{};CHECK(!cpu.setFrequency(hz,clock));run(cpu,2);
    const auto saved=*ram;auto registers=[&]{std::array<uint64_t,17> values{};for(unsigned i=0;i<16;++i)values[i]=reg(cpu,i);values[16]=reg(cpu,25);return values;};const auto savedRegisters=registers();
    LqCpuCheckpointState origin{},opened{};CHECK(!cpu.checkpoint(origin));
    Scheduler scheduler(1,[]{return false;});const auto view=scheduler.acceptedAccessView();
    auto producer=scheduler.registerInputProducer(lasecsimul::simulation::InputDomain::Kind::BorrowedMemory);
    CheckedMemoryBus bus;bus.setAccessGuard([&](bool){CHECK(producer.invalidate());if(!view.available())throw std::logic_error("private borrowed RAM");});
    const CheckedMemoryRegion regions[]={{0x20000000,static_cast<uint32_t>(ram->size()),7,ram->data(),ram},
                                         {0x21000000,static_cast<uint32_t>(ram->size()),5,ram->data(),ram}};bus.bind(regions);
    unsigned restores=0,denied=0,controllerChanges=0;uint64_t active=0;
    auto event=Scheduler::makeSettledTimer([&]{
        active=scheduler.guardSpeculation([&]{
            CHECK(!view.available());++restores;
            if(mode==L"restore-fail" && restores==1)throw std::runtime_error("injected restoration failure");
            LqCpuCheckpointResolution abort{sizeof(abort),0,opened.generation,opened.token,0};LqCpuCheckpointState state{};CHECK(!cpu.resolveCheckpoint(abort,state));
            CHECK(*ram==saved && registers()==savedRegisters);
        });auto poll=scheduler.speculationPoll(active);scheduler.reserveSpeculationAccess(active);
        LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,origin.generation,ram->size(),0,0};CHECK(!cpu.beginCheckpointPrefix(config,opened));
        run(cpu,16);CHECK(*ram!=saved);uint32_t value=0xfeed;
        try{
            if(mode==L"read")(void)bus.read(0x21000000,4,value);
            else if(mode==L"write")(void)bus.write(0x20000000,4,0);
            else if(mode==L"drain")(void)bus.takeWrites();
            else {bus.guardAccess(true);++controllerChanges;}
        }catch(const std::logic_error&){++denied;}
        CHECK(denied==1 && value==0xfeed && !controllerChanges && poll.cancelled() && scheduler.nowNs()==1000);
    });scheduler.setTimer(event,1000,LockstepSync::Soft,1);
    bool failed=false;try{scheduler.runUntil(1000);}catch(const std::runtime_error&){failed=true;}
    CHECK(failed==(mode==L"restore-fail"));
    if(failed){CHECK(!view.available());uint32_t value=123;try{(void)bus.read(0x20000000,4,value);}catch(const std::logic_error&){++denied;}CHECK(value==123 && denied==2);scheduler.rollbackSpeculation(active);}
    CHECK(view.available() && restores==(failed?2u:1u) && *ram==saved && registers()==savedRegisters && bus.takeWrites().empty());
    LqCpuCheckpointState final{};CHECK(!cpu.checkpoint(final) && !final.token && final.current_cycles==origin.current_cycles);
    CHECK(final.own.now_ps==origin.own.now_ps && final.own.phase==origin.own.phase && final.own.denominator==origin.own.denominator && final.own.period_num==origin.own.period_num && final.own.frequency_hz==origin.own.frequency_hz);
    CHECK(bus.write(0x20000000+120000,1,0x55)==LQ_MEM_OK);auto expected=saved;expected[120000]=0x55;CHECK(*ram==expected && bus.takeWrites().size()==2);
    for(unsigned attempt=0;;++attempt){const int status=cpu.close();if(!status)break;CHECK(attempt<1000 && (status==-EAGAIN || status==-EBUSY));std::this_thread::sleep_for(std::chrono::milliseconds(1));}bus.release();
    std::printf("Native borrowed memory passed: hz=%llu RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0 privateReadsExposed=0 privateWrites=0 acceptedWrites=1 restoreAttempts=%u\n",(unsigned long long)hz,restores);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
