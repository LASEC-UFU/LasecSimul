// Experimental prefix commit through the production Core session owner.
// SPDX-License-Identifier: GPL-3.0-or-later
#define wmain previous_checkpoint_wmain
#include "core_checked_checkpoint_api.cpp"
#undef wmain
#include <array>
struct PrefixTrace {uint32_t address,value;unsigned size;uint64_t cycle;
    bool operator==(const PrefixTrace&)const=default;};
static uint64_t prefixReg(CheckedCpuSession& s,unsigned i)
{return reg(s,i==16?25:i);}
int wmain(int argc,wchar_t** argv)
{
    VERIFY(argc==7);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    std::ifstream input(std::filesystem::path(argv[2]),std::ios::binary);
    std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(input)),{});VERIFY(!descriptor.empty());
    const uint64_t hz=std::wcstoull(argv[3],nullptr,10);
    std::wstring kind=argv[4];const bool legacyHelper=kind.starts_with(L"legacy-");
    if(legacyHelper)kind.erase(0,7);
    const bool candidate=!std::wcscmp(argv[5],L"candidate");
    const bool eligible=kind==L"plain" || kind==L"it-true" || kind==L"it-false";
    std::vector<PrefixTrace> trace;unsigned reads=0;
    CheckedCpuSession s(argv[1],"cortex-m4f",descriptor,{
        [&](uint32_t a,unsigned z,uint64_t c,LqMmioResult& r){r.exit=true;
            const uint32_t v=55+reads++;trace.push_back({a,v,z,c});return v;},
        [&](uint32_t a,uint32_t v,unsigned z,uint64_t c,LqMmioResult& r){r.exit=true;trace.push_back({a,v,z,c});}});
    if(kind==L"reject-prefix"){
        bool refused=false;try{(void)s.start();}catch(const std::runtime_error& e){refused=std::string(e.what()).find("checkpoint prefix capability")!=std::string::npos;}
        VERIFY(refused && s.closed());std::puts("Core prefix metadata rejected before create");return 0;
    }
    VERIFY(!s.start() && s.supportsCheckpoint());
    if(kind==L"absent-prefix"){
        VERIFY(!s.supportsCheckpointPrefix());LqCpuCheckpointConfig config{};LqCpuCheckpointResolution resolution{};
        refusal([&](auto& out){return s.beginCheckpointPrefix(config,out);},-ENOTSUP);
        refusal([&](auto& out){return s.commitCheckpointPrefix(resolution,out);},-ENOTSUP);
        closeSession(s);std::puts("Core prefix absence preserved outputs");return 0;
    }
    VERIFY(s.supportsCheckpointPrefix());
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    put32(*flash,0,0x2001f000);put32(*flash,4,0x101);put32(*flash,84,0x201);
    (*flash)[0x200]=0x10;(*flash)[0x201]=0x60;(*flash)[0x202]=0x70;(*flash)[0x203]=0x47;
    size_t at=0x100;unsigned instructions=0;
    auto emit=[&](uint16_t op){(*flash)[at++]=uint8_t(op);(*flash)[at++]=uint8_t(op>>8);++instructions;};
    auto literal=[&](unsigned rd,size_t location){const size_t pc=(at+4)&~size_t(3);
        VERIFY(location>=pc && (location-pc)%4==0 && location-pc<1024);emit(uint16_t(0x4800|(rd<<8)|((location-pc)/4)));};
    emit(0x2003);literal(1,0x180);emit(0x6008);emit(0x3001);
    if(kind==L"sp")emit(0xb401);
    if(kind==L"system")emit(0xb672);
    literal(2,0x184);
    if(kind==L"it-true" || kind==L"it-false"){emit(kind==L"it-true"?0x2804:0x2805);emit(0xbf08);}
    if(kind==L"multi" || kind==L"mixed")emit(0xc203);
    else if(kind==L"wide"){emit(0xf8c2);emit(0x0000);--instructions;}
    else emit(0x6010);
    emit(0x3001);emit(0x6048);literal(2,0x188);emit(0x6813);emit(0x608b);emit(0xe7fe);
    put32(*flash,0x180,0x20000000);put32(*flash,0x184,kind==L"mixed"?0x2001fffc:0x40000000);put32(*flash,0x188,0x40000000);
    VERIFY(!s.map(0,flash,kind==L"writable"?7:5) && !s.map(0x20000000,ram,7));
    if(kind==L"alias")VERIFY(!s.map(0x30000000,flash,3));
    VERIFY(!s.mapMmio(0x40000000,4096,3) && !s.mapMmio(0x20020000,4096,3) && !s.reset(LQ_RESET_POWER));
    LqCpuClockState clock{};VERIFY(!s.setFrequency(hz,clock));
    LqCpuCheckedRun ready{};VERIFY(!s.run(0,ready));const uint64_t origin=cycles(s);
    if(kind==L"stack-host" || kind==L"stack-mixed" || kind==L"vector-host"){
        write32(s,0xe000e100,1u<<5);
        if(kind==L"vector-host")write32(s,0xe000ed08,0x40000000);
        VERIFY(!s.setReg(15,0x10b) && !s.setReg(0,0x1234));
        if(kind!=L"vector-host")VERIFY(!s.setReg(13,kind==L"stack-host"?0x20020020:0x20020010));
        VERIFY(!s.setIrq(5,true));
        LqCpuCheckpointState idle{},opened{},preview{},resolved{};VERIFY(!s.checkpoint(idle));
        const auto originalRam=*ram;std::array<uint64_t,17> originalRegs{};
        for(unsigned i=0;i<17;++i)originalRegs[i]=prefixReg(s,i);
        LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,idle.generation,256*1024,0,0};
        VERIFY(!(legacyHelper?s.beginCheckpoint(config,opened):s.beginCheckpointPrefix(config,opened)));LqCpuCheckedRun blocked{};
        for(unsigned retry=0;retry<64;++retry){VERIFY(!s.run(64,blocked) && !blocked.time_status && trace.empty());
            VERIFY(!s.checkpoint(preview));if(preview.flags&LQ_CPU_CHECKPOINT_MMIO_BLOCKED)break;VERIFY(retry<63);}
        if(kind==L"stack-mixed")VERIFY(*ram!=originalRam && (*ram)[ram->size()-16]==0x34);
        LqCpuCheckpointResolution resolution{sizeof(resolution),1,opened.generation,opened.token,0};
        refusal([&](auto& out){return s.commitCheckpointPrefix(resolution,out);},legacyHelper?-ENOTSUP:-EAGAIN);
        refusal([&](auto& out){return s.resolveCheckpoint(resolution,out);},-EAGAIN);
        VERIFY(s.requestExit());resolution.commit=0;
        VERIFY(!s.resolveCheckpoint(resolution,resolved) && *ram==originalRam && same(resolved.own,idle.own));
        for(unsigned i=0;i<17;++i)VERIFY(prefixReg(s,i)==originalRegs[i]);
        LqCpuCheckedRun exited{};VERIFY(!s.run(0,exited) && !exited.time_status && !exited.result.instructions && exited.result.stop==LQ_STOP_EXIT);
        VERIFY(!s.setIrq(5,false) && !s.reset(LQ_RESET_POWER));closeSession(s);
        std::puts("Helper-memory barrier/rollback/RCU checks passed");return 0;
    }
    if(kind==L"exception-transition"){
        write32(s,0xe000e100,1u<<5);VERIFY(!s.setReg(15,0x10b) && !s.setReg(2,0x40000000) && !s.setIrq(5,true));
        LqCpuCheckpointState idle{},opened{},preview{},resolved{};VERIFY(!s.checkpoint(idle));
        LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,idle.generation,256*1024,0,0};
        VERIFY(!s.beginCheckpointPrefix(config,opened));LqCpuCheckedRun blocked{};
        for(unsigned retry=0;retry<64;++retry){VERIFY(!s.run(64,blocked) && !blocked.time_status && trace.empty());
            VERIFY(!s.checkpoint(preview));if(preview.flags&LQ_CPU_CHECKPOINT_MMIO_BLOCKED)break;VERIFY(retry<63);}
        LqCpuCheckpointResolution resolution{sizeof(resolution),1,opened.generation,opened.token,0};
        refusal([&](auto& out){return s.commitCheckpointPrefix(resolution,out);},-EAGAIN);
        resolution.commit=0;VERIFY(!s.resolveCheckpoint(resolution,resolved) && !s.setIrq(5,false));
        VERIFY(!s.reset(LQ_RESET_POWER));closeSession(s);std::puts("Exception-transition prefix refused without host effects");return 0;
    }
    uint64_t accepted=0;
    if(candidate){
        LqCpuCheckpointState idle{},opened{},preview{},resolved{};VERIFY(!s.checkpoint(idle));
        LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,idle.generation,256*1024,0,0};
        VERIFY(!s.beginCheckpoint(config,opened));
        LqCpuCheckpointResolution legacy{sizeof(legacy),1,opened.generation,opened.token,0};
        refusal([&](auto& out){return s.commitCheckpointPrefix(legacy,out);},-ENOTSUP);
        legacy.commit=0;VERIFY(!s.resolveCheckpoint(legacy,resolved));
        VERIFY(!s.beginCheckpointPrefix(config,opened));
        LqCpuCheckedRun blocked{};
        for(unsigned retry=0;retry<64;++retry){VERIFY(!s.run(64,blocked) && !blocked.time_status && trace.empty());
            VERIFY(!s.checkpoint(preview));if(preview.flags&LQ_CPU_CHECKPOINT_MMIO_BLOCKED)break;VERIFY(retry<63);}
        VERIFY(!s.checkpoint(preview) && preview.current_cycles>origin);
        const auto privateRam=*ram;std::array<uint64_t,17> privateRegs{};
        for(unsigned i=0;i<17;++i)privateRegs[i]=prefixReg(s,i);
        LqCpuCheckpointResolution resolution{sizeof(resolution),1,opened.generation,opened.token,0};
        refusal([&](auto& out){return s.resolveCheckpoint(resolution,out);},-EAGAIN);
        auto bad=resolution;bad.commit=0;refusal([&](auto& out){return s.commitCheckpointPrefix(bad,out);},-EINVAL);
        bad=resolution;++bad.token;refusal([&](auto& out){return s.commitCheckpointPrefix(bad,out);},-EINVAL);
        if(eligible){
            VERIFY(s.requestExit());
            VERIFY(!s.commitCheckpointPrefix(resolution,resolved));accepted=preview.current_cycles-origin;
            VERIFY(same(resolved.own,preview.own) && *ram==privateRam && cycles(s)==preview.current_cycles);
            for(unsigned i=0;i<17;++i)VERIFY(prefixReg(s,i)==privateRegs[i]);
            LqCpuCheckedRun exited{};VERIFY(!s.run(0,exited) && !exited.time_status && !exited.result.instructions && exited.result.stop==LQ_STOP_EXIT);
        }else{
            if(kind==L"mixed")VERIFY((*ram)[ram->size()-4]==4);
            refusal([&](auto& out){return s.commitCheckpointPrefix(resolution,out);},-EAGAIN);
            VERIFY(*ram==privateRam);resolution.commit=0;VERIFY(!s.resolveCheckpoint(resolution,resolved));
            VERIFY(cycles(s)==origin && std::all_of(ram->begin(),ram->end(),[](uint8_t v){return v==0;}));
        }
    }
    run(s,instructions+2-accepted,1);LqCpuCheckpointState final{};VERIFY(!s.checkpoint(final));
    std::ofstream output(std::filesystem::path(argv[6]),std::ios::binary);
    output.write(reinterpret_cast<const char*>(ram->data()),std::streamsize(ram->size()));output.close();VERIFY(output);
    std::printf("prefixState={\"cycles\":%llu,\"ps\":%lld,\"phase\":%llu,\"regs\":[",
        (unsigned long long)cycles(s),(long long)final.own.now_ps,(unsigned long long)final.own.phase);
    for(unsigned i=0;i<17;++i)std::printf("%s%llu",i?",":"",(unsigned long long)prefixReg(s,i));
    std::printf("],\"trace\":[");
    for(size_t i=0;i<trace.size();++i){const auto& t=trace[i];std::printf("%s[%u,%u,%u,%llu]",i?",":"",t.address,t.value,t.size,(unsigned long long)t.cycle);}
    std::puts("]}");VERIFY(!trace.empty() && !s.takeCallbackFailure());closeSession(s);
    std::puts("Core prefix RAM/register/clock/MMIO checks passed");return 0;
}
