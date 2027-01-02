/* Public checked ABI, per-instance pre-MMIO admission capability and exact state oracle.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lqemu/cpu_service.h"
#include "lqemu/cpu_clock.h"
#include "lqemu/cpu_io_admission.h"

static const LqCpuEngineChecked *api;
static const LqCpuServiceApi *service_api;
static LqCpu *cpu;
static LqCpuService *service;
static uint8_t flash[4096],ram[4096];
static uint64_t allowed;
static unsigned callbacks,reads,violation,failure,contract_checks,reentry_checks;
static const LqCpuIoAdmissionApi *admission_api;
#define REQUIRE(c) do{if(!(c)){fprintf(stderr,"rendezvous line=%d expression=%s\n",__LINE__,#c);failure=1;goto cleanup;}}while(0)


static int public_gate(uint64_t boundary,unsigned enabled,uint64_t *stats)
{
    LqCpuIoAdmissionState current;int status=admission_api->get(cpu,&current);if(status)return status;
    if(current.error)return current.error;
    stats[0]=current.deferrals;stats[1]=current.cycle;stats[2]=current.address;stats[3]=current.size;stats[4]=current.write;
    LqCpuIoAdmissionConfig config={current.generation,current.revision,boundary,boundary,enabled,0};
    return admission_api->configure(cpu,&config,&current);
}
static DWORD WINAPI foreign_owner(void *opaque)
{
    LqCpuIoAdmissionState sentinel,actual;memset(&sentinel,0xa5,sizeof(sentinel));actual=sentinel;
    int status=admission_api->get(cpu,&actual);
    *(unsigned *)opaque=(status==-EPERM && !memcmp(&actual,&sentinel,sizeof(actual)));
    return 0;
}
static int contract(const LqCpuClockApi *clock)
{
#define VERIFY(c) do{if(!(c)){fprintf(stderr,"admission contract line=%d expression=%s\n",__LINE__,#c);return 1;}++contract_checks;}while(0)
    LqCpuIoAdmissionState initial,out,sentinel,current;memset(&sentinel,0xa5,sizeof(sentinel));
    VERIFY(!admission_api->get(cpu,&initial) && initial.generation && !initial.flags && !initial.revision && !initial.error);
    VERIFY(admission_api->get(cpu,NULL)==-EINVAL);
    LqCpuIoAdmissionConfig config={initial.generation,0,0,0,0,0};out=sentinel;
    VERIFY(admission_api->configure(cpu,NULL,&out)==-EINVAL && !memcmp(&out,&sentinel,sizeof(out)));
    VERIFY(admission_api->configure(cpu,&config,NULL)==-EINVAL);
    config.enabled=2;VERIFY(admission_api->configure(cpu,&config,&out)==-EINVAL && !memcmp(&out,&sentinel,sizeof(out)));
    config.enabled=0;config.reserved=1;VERIFY(admission_api->configure(cpu,&config,&out)==-EINVAL && !memcmp(&out,&sentinel,sizeof(out)));
    config.reserved=0;++config.generation;VERIFY(admission_api->configure(cpu,&config,&out)==-EINVAL && !memcmp(&out,&sentinel,sizeof(out)));
    config.generation=initial.generation;VERIFY(!admission_api->get(cpu,&current) && !memcmp(&current,&initial,sizeof(current)));
    VERIFY(!admission_api->configure(cpu,&config,&out) && out.revision==1);
    out=sentinel;VERIFY(admission_api->configure(cpu,&config,&out)==-EAGAIN && !memcmp(&out,&sentinel,sizeof(out)));
    VERIFY(!admission_api->get(cpu,&current));config=(LqCpuIoAdmissionConfig){current.generation,current.revision,3,9,1,0};
    VERIFY(!admission_api->configure(cpu,&config,&out) && out.allowed_cycle==3 && out.write_allowed_cycle==9);
    unsigned foreign=0;HANDLE thread=CreateThread(NULL,0,foreign_owner,&foreign,0,NULL);VERIFY(thread);
    DWORD wait=WaitForSingleObject(thread,3000);CloseHandle(thread);VERIFY(wait==WAIT_OBJECT_0 && foreign);
    VERIFY(!admission_api->get(cpu,&current));config=(LqCpuIoAdmissionConfig){current.generation,current.revision,0,0,1,0};
    VERIFY(!admission_api->configure(cpu,&config,&out) && out.flags==LQ_CPU_IO_ADMISSION_ENABLED);
    VERIFY(api->set_reg(cpu,0,99)==-EBUSY);uint64_t r0=1;unsigned bits=0;VERIFY(!api->get_reg(cpu,0,&r0,&bits) && !r0);
    VERIFY(api->map(cpu,0x50000000,4,NULL,3)==-EBUSY);
    uint32_t word=0;VERIFY(api->debug_access(cpu,0x20000000,&word,4,true)==-EBUSY);
    LqCpuClockState clock_out;memset(&clock_out,0xa5,sizeof(clock_out));LqCpuClockState clock_before=clock_out;
    VERIFY(clock->set_hz(cpu,100000000,&clock_out)==-EBUSY && !memcmp(&clock_out,&clock_before,sizeof(clock_out)));
    size_t needed=0;int status=api->save(cpu,NULL,0,&needed);
    VERIFY(status==(service_api?-ENOTSUP:-EBUSY) && !needed);
    VERIFY(api->load(cpu,&word,sizeof(word))==(service_api?-ENOTSUP:-EBUSY));
    VERIFY(api->breakpoint(cpu,0x100,true)==-EBUSY && api->watchpoint(cpu,0x20000000,4,3,true)==-EBUSY);
    VERIFY(api->invalidate(cpu,0x20000000,4)==-EBUSY);
    current=out;config=(LqCpuIoAdmissionConfig){current.generation,current.revision,0,0,0,0};
    VERIFY(!admission_api->configure(cpu,&config,&out) && !out.flags);
    VERIFY(!admission_api->get(cpu,&current) && !memcmp(&current,&out,sizeof(out)));
#undef VERIFY
    return 0;
}

static void event(uint32_t address,uint32_t value,unsigned size,uint64_t cycle,bool write)
{
    if(admission_api){
        LqCpuIoAdmissionState sentinel,state;memset(&sentinel,0xa5,sizeof(sentinel));state=sentinel;
        if(admission_api->get(cpu,&state)>=0 || memcmp(&state,&sentinel,sizeof(state)))violation=1;
        else ++reentry_checks;
    }
    ++callbacks;
    if (cycle>allowed) violation=1;
    printf("io={\"cycle\":%" PRIu64 ",\"address\":%u,\"value\":%u,\"size\":%u,\"write\":%s}\n",
        cycle,address,value,size,write?"true":"false");
}
static uint32_t read_mmio(void *o,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    (void)o;uint32_t value=(size==2?0xab00u:0x12340000u)|++reads;
    event(address,value,size,cycle,false);if(violation)result->exit=true;return value;
}
static void write_mmio(void *o,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *result)
{(void)o;event(address,value,size,cycle,true);if(violation)result->exit=true;}

int wmain(int argc,wchar_t **argv)
{
    void *descriptor=NULL;FILE *file=NULL;unsigned calls=0,repeats=0,irq_injected=0;
    uint64_t total=0,stats[5]={0},last_denials=0;bool repeat=false,finished=false;
    typedef int (*Gate)(uint64_t,unsigned,uint64_t *);Gate gate=NULL;
    REQUIRE(argc==8);
    bool shared=!wcscmp(argv[4],L"service");REQUIRE(shared || !wcscmp(argv[4],L"exclusive"));
    unsigned mode=(unsigned)wcstoul(argv[5],NULL,10);REQUIRE(mode<=2);
    unsigned variant=(unsigned)wcstoul(argv[6],NULL,10);REQUIRE(variant<8);
    uint64_t hz=_wcstoui64(argv[7],NULL,10);REQUIRE(hz==12000000 || hz==16000000);
    const unsigned expected_instructions=variant>=6?49:variant==3?45:variant==4?41:43;
    file=_wfopen(argv[2],L"rb");REQUIRE(file && !fseek(file,0,SEEK_END));long length=ftell(file);
    REQUIRE(length>0 && !fseek(file,0,SEEK_SET));descriptor=malloc((size_t)length);
    REQUIRE(descriptor && fread(descriptor,1,(size_t)length,file)==(size_t)length);fclose(file);file=NULL;
    file=_wfopen(argv[3],L"rb");REQUIRE(file && fread(flash,1,sizeof(flash),file)>0);fclose(file);file=NULL;
    HMODULE module=LoadLibraryExW(argv[1],NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);REQUIRE(module);
    typedef const LqCpuIoAdmissionApi *(*AdmissionLookup)(const char*,uint32_t);
    AdmissionLookup lookup_admission=(AdmissionLookup)GetProcAddress(module,"lq_cpu_io_admission_api");
    if(lookup_admission){
        REQUIRE(!lookup_admission("unknown",LQ_CPU_IO_ADMISSION_API_VERSION) && !lookup_admission("tcg-arm",LQ_CPU_IO_ADMISSION_API_VERSION+1));
        admission_api=lookup_admission(shared?"tcg-arm-service":"tcg-arm",LQ_CPU_IO_ADMISSION_API_VERSION);
        // Legacy providers may export this symbol but return an older ABI.
        // Keep them usable as the no-admission reference control.
        if(admission_api && admission_api->api_version!=LQ_CPU_IO_ADMISSION_API_VERSION)admission_api=NULL;
        if(admission_api){REQUIRE(admission_api->struct_size>=offsetof(LqCpuIoAdmissionApi,run_admitted) && !admission_api->reserved && admission_api->get && admission_api->configure);
            if(mode==2)REQUIRE(admission_api->struct_size>=offsetof(LqCpuIoAdmissionApi,run_admitted)+sizeof(admission_api->run_admitted) && admission_api->run_admitted);
            gate=public_gate;}
    }
    REQUIRE(mode==0 || gate);
    LqCpuHost host={NULL,read_mmio,write_mmio};LqCpuCreateInfo info={LQ_CPU_CHECKED_API_VERSION,"cortex-m4f",descriptor,(size_t)length};
    if(shared){
        typedef const LqCpuServiceApi *(*Lookup)(const char*,uint32_t);Lookup lookup=(Lookup)GetProcAddress(module,"lq_cpu_service_api");
        REQUIRE(lookup);service_api=lookup("tcg-arm",LQ_CPU_SERVICE_API_VERSION);REQUIRE(service_api);
        api=service_api->cpu;LqCpuServiceInfo request={LQ_CPU_SERVICE_API_VERSION,1,&info};
        REQUIRE(!service_api->create(&request,&service));int status;unsigned tries=0;
        do{status=service_api->start(service);if(status==-EAGAIN)Sleep(1);}while(status==-EAGAIN && ++tries<3000);
        REQUIRE(!status && !service_api->open(service,0,&host,&cpu));
    }else{
        typedef const LqCpuEngineChecked *(*Lookup)(const char*,uint32_t);Lookup lookup=(Lookup)GetProcAddress(module,"lq_cpu_engine_checked");
        REQUIRE(lookup);api=lookup("tcg-arm",LQ_CPU_CHECKED_API_VERSION);REQUIRE(api && !api->create(&info,&host,&cpu));
    }
    REQUIRE(api && !api->start(cpu));
    REQUIRE(!api->map(cpu,0,sizeof(flash),flash,5) && !api->map(cpu,0x20000000,sizeof(ram),ram,3));
    REQUIRE(!api->map(cpu,0x40000000,4096,NULL,3) && !api->reset(cpu,LQ_RESET_POWER));
    typedef const LqCpuClockApi *(*ClockLookup)(const char*,uint32_t);ClockLookup clock_lookup=(ClockLookup)GetProcAddress(module,"lq_cpu_clock_api");
    REQUIRE(clock_lookup);const LqCpuClockApi *clock=clock_lookup(shared?"tcg-arm-service":"tcg-arm",LQ_CPU_CLOCK_API_VERSION);REQUIRE(clock);
    LqCpuClockState initial;REQUIRE(!clock->set_hz(cpu,hz,&initial) && !initial.now_ps && !initial.phase);
    if(admission_api)REQUIRE(!contract(clock));
    while(!finished && calls<128){
        uint64_t before=0;REQUIRE(!api->cycles(cpu,&before));
        if(!mode)allowed=before;
        const uint64_t input_cycle=variant==7?20:39;
        if(variant==7 && before==input_cycle)allowed=input_cycle;
        if(variant>=6 && !irq_injected && before==input_cycle && allowed==input_cycle){
            REQUIRE(!api->set_irq(cpu,0,true) && !api->set_irq(cpu,0,false));irq_injected=1;
        }
        if(gate && mode!=2)REQUIRE(!gate(allowed,mode==1?1:0,stats));
        unsigned before_callbacks=callbacks;LqCpuCheckedRun result;LqCpuIoAdmissionState admissionReceipt={0};
        uint64_t grant=mode?64:1;
        if(variant==7 && mode!=4 && !irq_injected && before<input_cycle && grant>input_cycle-before)grant=input_cycle-before;
        int run_status;
        if(mode==2){LqCpuIoAdmissionState state;REQUIRE(!admission_api->get(cpu,&state));
            LqCpuIoAdmissionConfig config={state.generation,state.revision,allowed,allowed,1,0};
            run_status=admission_api->run_admitted(cpu,&config,grant,&result,&admissionReceipt);REQUIRE(run_status>=0 && !admissionReceipt.error);
            stats[0]=admissionReceipt.deferrals;stats[1]=admissionReceipt.cycle;stats[2]=admissionReceipt.address;
            stats[3]=admissionReceipt.size;stats[4]=admissionReceipt.write;
            LqCpuIoAdmissionState disabled;REQUIRE(!admission_api->get(cpu,&disabled) && !disabled.flags);
        }else run_status=api->run(cpu,grant,&result);
        REQUIRE(((!run_status && result.has_stop) || (run_status==LQ_CPU_RUN_SERVICE && !result.has_stop)) && !result.time_status);
        ++calls;REQUIRE(!violation);total+=result.result.instructions;
        uint64_t cycles=0;REQUIRE(!api->cycles(cpu,&cycles) && cycles==before+result.result.cycles && total==cycles);
        REQUIRE(variant!=7 || irq_injected || cycles<=input_cycle);
        uint64_t registers[17];for(unsigned i=0;i<17;++i){unsigned bits=0;
            REQUIRE(!api->get_reg(cpu,i==16?25:i,&registers[i],&bits) && bits==32);}
        LqCpuClockState now;REQUIRE(!clock->get(cpu,&now));
        REQUIRE(now.frequency_hz==hz && now.denominator && now.phase<now.denominator);
        REQUIRE((__uint128_t)now.period_num*hz==(__uint128_t)1000000000000ULL*now.denominator);
        REQUIRE(((__uint128_t)now.now_ps*now.denominator+now.phase)*hz==(__uint128_t)cycles*1000000000000ULL*now.denominator);
        uint64_t memory_hash=UINT64_C(14695981039346656037);
        for(unsigned i=0;i<sizeof(ram);++i)memory_hash=(memory_hash^ram[i])*UINT64_C(1099511628211);
        printf("state={\"cycles\":%" PRIu64 ",\"ps\":%" PRId64 ",\"phase\":%" PRIu64 ",\"denominator\":%" PRIu64 ",\"memoryHash\":%" PRIu64 ",\"registers\":[",cycles,now.now_ps,now.phase,now.denominator,memory_hash);
        for(unsigned i=0;i<17;++i)printf("%s%" PRIu64,i?",":"",registers[i]);printf("]}\n");
        if(mode && (!result.has_stop || result.result.stop!=LQ_STOP_SLEEP)){
            if(mode!=2)REQUIRE(gate && !gate(allowed,1,stats));
            if(stats[0]==last_denials){
                REQUIRE(run_status==LQ_CPU_RUN_SERVICE || (variant==7 && cycles==input_cycle && result.result.cycles==grant && callbacks==before_callbacks) ||
                    (!result.result.cycles && !result.result.instructions && callbacks==before_callbacks));
                continue;
            }
            REQUIRE(stats[0]==last_denials+1 && cycles==stats[1] && stats[1]>allowed);
            if(repeat){REQUIRE(!result.result.cycles && !result.result.instructions && callbacks==before_callbacks);
                ++repeats;allowed=stats[1];repeat=false;
            }else repeat=true;
            last_denials=stats[0];
        }
        finished=result.has_stop && result.result.stop==LQ_STOP_SLEEP;
    }
    REQUIRE(finished && total==expected_instructions && callbacks==(variant>=6?5:4) && reads==2 && (!mode || repeats==(variant==7?5:variant==6?6:variant==4?2:4)));
    if(variant>=6){uint64_t r7=0;unsigned bits=0;REQUIRE(irq_injected && !api->get_reg(cpu,7,&r7,&bits) && bits==32 && r7==1);}

    if(admission_api){
        REQUIRE(contract_checks>=20 && reentry_checks==callbacks);
        LqCpuIoAdmissionState before_reset,after_reset,sentinel,output;memset(&sentinel,0xa5,sizeof(sentinel));
        REQUIRE(!api->reset(cpu,LQ_RESET_POWER) && !admission_api->get(cpu,&before_reset) && !before_reset.flags);
        LqCpuIoAdmissionConfig config={before_reset.generation,before_reset.revision,0,0,1,0};
        REQUIRE(!admission_api->configure(cpu,&config,&before_reset));LqCpuCheckedRun pending;
        for(unsigned tries=0;tries<8;++tries){
            int status=api->run(cpu,64,&pending);REQUIRE(status>=0 && !pending.time_status && !admission_api->get(cpu,&before_reset));
            if(before_reset.flags&LQ_CPU_IO_ADMISSION_DEFERRED)break;
        }
        REQUIRE((before_reset.flags&LQ_CPU_IO_ADMISSION_DEFERRED) && !before_reset.error);
        REQUIRE(!api->reset(cpu,LQ_RESET_POWER) && !admission_api->get(cpu,&after_reset));
        REQUIRE(after_reset.generation>before_reset.generation && !after_reset.flags && !after_reset.revision && !after_reset.deferrals);
        output=sentinel;config=(LqCpuIoAdmissionConfig){before_reset.generation,before_reset.revision,0,0,1,0};
        REQUIRE(admission_api->configure(cpu,&config,&output)==-EINVAL && !memcmp(&output,&sentinel,sizeof(output)));
        if(shared){
            int status;unsigned tries=0;
            do{status=api->close(&cpu);if(status)Sleep(1);}while((status==-EAGAIN || status==-EBUSY) && ++tries<3000);
            REQUIRE(!status && !cpu && !service_api->open(service,0,&host,&cpu) && !api->start(cpu));
            REQUIRE(!admission_api->get(cpu,&output) && output.generation>after_reset.generation && !output.flags);
            output=sentinel;REQUIRE(admission_api->configure(cpu,&config,&output)==-EINVAL && !memcmp(&output,&sentinel,sizeof(output)));
        }
        printf("admissionLifecycle={\"passed\":true,\"checks\":%u,\"reentryRefusals\":%u,\"resetPending\":true,\"reopened\":%s}\n",contract_checks,reentry_checks,shared?"true":"false");
    }
cleanup:
    if(file)fclose(file);
    if(cpu){
        int status=0;unsigned tries=0;
        do{status=api->close(&cpu);if(status)Sleep(1);}while((status==-EAGAIN || status==-EBUSY) && ++tries<3000);
        if(status || cpu)failure=1;
    }
    if(service){
        int status=0;unsigned tries=0;
        do{status=service_api->close(&service);if(status)Sleep(1);}while((status==-EAGAIN || status==-EBUSY) && ++tries<3000);
        if(status || service)failure=1;
    }
    free(descriptor);
    printf("rendezvousResult={\"passed\":%s,\"calls\":%u,\"instructions\":%" PRIu64 ",\"callbacks\":%u,\"reads\":%u,\"repeatedDenials\":%u,\"irqInjected\":%u,\"violation\":%u,\"handlesCleared\":%s,\"ramHex\":\"",
        failure?"false":"true",calls,total,callbacks,reads,repeats,irq_injected,violation,(!cpu && !service)?"true":"false");
    for(unsigned i=0;i<sizeof(ram);++i)printf("%02x",ram[i]);puts("\"}");
    return (int)failure;
}
