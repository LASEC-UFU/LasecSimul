/* Finite, opt-in AVRe checked provider experiment. No board acceptance.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/cpu_checked.h"
#include "lqemu/cpu_step.h"
#include "lqemu/cpu_step_events.h"
#include "lqemu/chip_cpu.h"
#include "prototype.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef volatile LONG Atomic;
static int take(Atomic *p) { return (int)InterlockedExchange(p,0); }
static int peek(Atomic *p) { return (int)InterlockedCompareExchange(p,0,0); }
static void put(Atomic *p,int value) { InterlockedExchange(p,(LONG)value); }
static void init_atomic(Atomic *p) { put(p,0); }
#else
#include <stdatomic.h>
typedef atomic_int Atomic;
static int take(Atomic *p) { return atomic_exchange(p,0); }
static int peek(Atomic *p) { return atomic_load(p); }
static void put(Atomic *p,int value) { atomic_store(p,value); }
static void init_atomic(Atomic *p) { atomic_init(p,0); }
#endif
#ifdef _MSC_VER
static __declspec(thread) unsigned char thread_token;
static __declspec(thread) unsigned callback_depth;
#else
static _Thread_local unsigned char thread_token;
static _Thread_local unsigned callback_depth;
#endif
#define DATA_TAG UINT32_C(0x800000)
#define IO_FIRST 0x20u
#define IO_BYTES 0xe0u
#define BREAK_LIMIT 8u
struct LqCpu {
    const void *owner;
    const LqAvrPrototypeProfile *profile;
    LqCpuHost host;
    LqAvrPrototype core;
    LqAvrPrototype prepared;
    LqCpuStepPlan plan;
    uint64_t next_token;
    uint64_t completed_token;
    uint32_t completed_irq;
    bool planning;
    uint8_t *flash,*ram;
    /* Finite AVRe I/O space: exact per-byte permissions, no arbitrary
     * window-count ceiling or range scan on every peripheral access. */
    uint8_t io_access[IO_BYTES];
    uint32_t breaks[BREAK_LIMIT];unsigned break_count;
    uint64_t levels;
    bool started,initialized,busy,failed;
    Atomic accepts_exit,exit_requested;
};
static bool overlap(const void *a,size_t n,const void *b,size_t m)
{const uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;return n && m && (x<=y?y-x<n:x-y<m);}
static int guard(LqCpu *cpu)
{
    if(!cpu)return -EINVAL;
    if(!cpu->started)return -EBUSY;
    if(cpu->owner!=&thread_token)return -EPERM;
    return cpu->busy || callback_depth?-EBUSY:0;
}
static bool io_allowed(LqCpu *cpu,uint16_t address,unsigned access)
{
    return address>=IO_FIRST && address<0x100 && (cpu->io_access[address-IO_FIRST]&access);
}
static int io_read(void *opaque,uint16_t address,uint64_t cycle,uint8_t *value)
{
    LqCpu *cpu=opaque;
    if(!cpu->host.mmio_read || !io_allowed(cpu,address,LQ_ACCESS_READ))return -ENOTSUP;
    LqMmioResult result={0};
    ++callback_depth;
    *value=(uint8_t)cpu->host.mmio_read(cpu->host.opaque,DATA_TAG+address,1,cycle,&result);
    --callback_depth;
    return 0; /* Every I/O yields; repeatable/holds_until never skip accesses. */
}
static int io_write(void *opaque,uint16_t address,uint8_t value,uint64_t cycle)
{
    LqCpu *cpu=opaque;
    if(!cpu->host.mmio_write || !io_allowed(cpu,address,LQ_ACCESS_WRITE))return -ENOTSUP;
    LqMmioResult result={0};
    ++callback_depth;
    cpu->host.mmio_write(cpu->host.opaque,DATA_TAG+address,value,1,cycle,&result);
    --callback_depth;
    return 0;
}
static int create_cpu(const LqCpuCreateInfo *info,const LqCpuHost *host,LqCpu **out)
{
    if(!info || !out || !info->model || info->api_version!=LQ_CPU_CHECKED_API_VERSION)return -EINVAL;
    if(callback_depth)return -EBUSY;
    const LqAvrPrototypeProfile *profile=lq_avr_prototype_profile(info->model);
    if(!profile)return -ENOTSUP;
    LqChipView view;LqChipCpuConfig config;
    if(!lq_chip_open(&view,info->descriptor,info->descriptor_size) ||
       !lq_chip_cpu_config(info->descriptor,info->descriptor_size,&config))return -EINVAL;
    if(config.format!=3 || strcmp(config.model,profile->name) || strcmp(config.architecture,"avre") ||
       config.reset_hz!=16000000 || config.external_irqs!=profile->irq_count || config.priority_bits ||
       lq_chip_count(&view,LQ_CHIP_MEMORY)!=2 || lq_chip_count(&view,LQ_CHIP_PERIPHERAL) ||
       lq_chip_count(&view,LQ_CHIP_CLOCK)!=1)return -ENOTSUP;
    unsigned flash=0,ram=0;
    for(uint32_t i=0;i<2;++i){
        const uint8_t *r=lq_chip_record(&view,LQ_CHIP_MEMORY,i);
        const uint32_t base=lq_chip_word(r,1),size=lq_chip_word(r,2),access=lq_chip_word(r,3),kind=lq_chip_word(r,4);
        if(base==0 && size==profile->flash_bytes && access==5 && kind==3)++flash;
        else if(base==DATA_TAG+profile->sram_base && size==profile->sram_bytes && access==3 && kind==1)++ram;
        else return -ENOTSUP;
    }
    const uint8_t *clock=lq_chip_record(&view,LQ_CHIP_CLOCK,0);
    if(flash!=1 || ram!=1 || lq_chip_word(clock,1)!=UINT32_MAX || lq_chip_word(clock,2)!=16000000 ||
       lq_chip_word(clock,3)!=1 || lq_chip_word(clock,4)!=1)return -ENOTSUP;
    LqCpu *cpu=calloc(1,sizeof(*cpu));if(!cpu)return -ENOMEM;
    cpu->profile=profile;if(host)cpu->host=*host;
    init_atomic(&cpu->accepts_exit);init_atomic(&cpu->exit_requested);
    *out=cpu;return 0;
}
static int start_cpu(LqCpu *cpu)
{
    if(!cpu)return -EINVAL;
    if(callback_depth)return -EBUSY;
    if(cpu->started)return cpu->owner==&thread_token?-EALREADY:-EPERM;
    cpu->owner=&thread_token;cpu->started=true;put(&cpu->accepts_exit,1);return 0;
}
static int close_cpu(LqCpu **slot)
{
    if(!slot)return -EINVAL;
    if(callback_depth)return -EBUSY;
    LqCpu *cpu=*slot;if(!cpu)return 0;
    if(cpu->started){const int status=guard(cpu);if(status)return status;}
    put(&cpu->accepts_exit,0);free(cpu);*slot=NULL;return 0;
}
static int map_cpu(LqCpu *cpu,uint32_t base,uint32_t size,void *host,unsigned access)
{
    int status=guard(cpu);if(status)return status;
    if(cpu->initialized)return -EBUSY;
    if(!size || !access || (access&~7u) || (uint64_t)base+size>UINT64_C(0x100000000))return -EINVAL;
    if(!host){
        if(base<DATA_TAG+0x20 || (uint64_t)base+size>DATA_TAG+0x100 || (access&4))return -ENOTSUP;
        const unsigned first=base-DATA_TAG-IO_FIRST;
        for(unsigned i=0;i<size;++i)if(cpu->io_access[first+i])return -EEXIST;
        memset(cpu->io_access+first,(int)access,size);return 0;
    }
    if(size>UINTPTR_MAX-(uintptr_t)host)return -EINVAL;
    if(overlap(host,size,cpu,sizeof(*cpu)) || overlap(host,size,cpu->flash,cpu->flash?cpu->profile->flash_bytes:0) ||
       overlap(host,size,cpu->ram,cpu->ram?cpu->profile->sram_bytes:0))return -EINVAL;
    if(base==0 && size==cpu->profile->flash_bytes && access==5){
        if(cpu->flash)return -EEXIST;
        cpu->flash=host;return 0;
    }
    if(base==DATA_TAG+cpu->profile->sram_base && size==cpu->profile->sram_bytes && access==3){
        if(cpu->ram)return -EEXIST;
        cpu->ram=host;return 0;
    }
    return -ENOTSUP;
}
static int reset_cpu(LqCpu *cpu,LqReset kind)
{
    int status=guard(cpu);if(status)return status;
    if(kind!=LQ_RESET_POWER && kind!=LQ_RESET_SYSTEM)return -EINVAL;
    if(cpu->planning)return -EBUSY;
    if(!cpu->flash || !cpu->ram)return -EBUSY;
    status=lq_avr_prototype_init(&cpu->core,cpu->profile->name,cpu->ram,cpu->profile->sram_bytes,0);
    if(status)return status;
    cpu->core.io=(LqAvrPrototypeIo){cpu,io_read,io_write};
    cpu->levels=0;cpu->failed=false;cpu->initialized=true;cpu->completed_token=0;cpu->completed_irq=LQ_CPU_STEP_NO_IRQ;take(&cpu->exit_requested);return 0;
}
static bool exit_cpu(LqCpu *cpu)
{if(!cpu || !peek(&cpu->accepts_exit))return false;put(&cpu->exit_requested,1);return true;}
static int run_cpu(LqCpu *cpu,uint64_t budget,LqCpuCheckedRun *out)
{
    int status=guard(cpu);if(status)return status;
    if(!out)return -EINVAL;
    if(!cpu->initialized)return -EBUSY;
    if(cpu->planning)return -EBUSY;
    if(cpu->failed)return -EIO;
    if(budget>UINT64_MAX-cpu->core.cycles)return -ERANGE;
    LqCpuCheckedRun answer={0};answer.has_stop=true;answer.result.stop=LQ_STOP_BUDGET;
    const uint64_t first_cycles=cpu->core.cycles,first_instructions=cpu->core.instructions;
    cpu->busy=true;
    for(;;){
        if(take(&cpu->exit_requested)){answer.result.stop=LQ_STOP_EXIT;break;}
        bool breakpoint=false;
        for(unsigned i=0;i<cpu->break_count;++i)if(cpu->breaks[i]==2u*cpu->core.pc)breakpoint=true;
        if(breakpoint){answer.result.stop=LQ_STOP_BREAKPOINT;break;}
        const uint64_t elapsed=cpu->core.cycles-first_cycles;
        if(elapsed==budget)break;
        unsigned used=0;
        const uint64_t io=cpu->core.io_events;
        cpu->core.irq_pending|=cpu->levels;
        status=lq_avr_prototype_step(&cpu->core,cpu->flash,cpu->profile->flash_bytes,
                                    budget-elapsed>UINT_MAX?UINT_MAX:(unsigned)(budget-elapsed),&used);
        if(status==-EAGAIN){status=0;break;}
        if(status){answer.has_stop=false;answer.native_service=status;cpu->failed=true;status=LQ_CPU_RUN_SERVICE;break;}
        if(cpu->core.io_events!=io){answer.result.stop=LQ_STOP_EXIT;take(&cpu->exit_requested);break;}
    }
    answer.result.cycles=cpu->core.cycles-first_cycles;
    answer.result.instructions=cpu->core.instructions-first_instructions;
    answer.result.pc=2u*cpu->core.pc;cpu->busy=false;*out=answer;return status;
}
static int irq_cpu(LqCpu *cpu,unsigned line,bool level)
{
    int status=guard(cpu);if(status)return status;
    if(!cpu->initialized)return -EBUSY;
    LqAvrPrototype candidate=cpu->core;
    status=lq_avr_prototype_irq(&candidate,line,level);if(status)return status;
    if(!cpu->planning)cpu->core.irq_pending=candidate.irq_pending;
    const uint64_t bit=UINT64_C(1)<<line;
    if(level)cpu->levels|=bit;else cpu->levels&=~bit;return 0;
}
static int cycles_cpu(LqCpu *cpu,uint64_t *out)
{
    int status=guard(cpu);if(status)return status;
    if(!out)return -EINVAL;
    if(!cpu->initialized)return -EBUSY;
    *out=cpu->core.cycles;return 0;
}
static int get_cpu(LqCpu *cpu,unsigned reg,uint64_t *value,unsigned *bits)
{
    int status=guard(cpu);if(status)return status;
    if(!value || !bits)return -EINVAL;
    if(!cpu->initialized)return -EBUSY;
    uint64_t v;unsigned b;
    if(reg<32){v=cpu->core.r[reg];b=8;}
    else if(reg==32){v=cpu->core.sreg;b=8;}
    else if(reg==33){v=cpu->core.sp;b=16;}
    else if(reg==34){v=2u*cpu->core.pc;b=32;}
    else return -EINVAL;
    *value=v;*bits=b;return 0;
}
static int set_cpu(LqCpu *cpu,unsigned reg,uint64_t value)
{
    int status=guard(cpu);if(status)return status;
    if(!cpu->initialized)return -EBUSY;
    if(cpu->planning || cpu->core.skip_cycles)return -EBUSY;
    if(reg<33 && value>255)return -ERANGE;
    if(reg<32)cpu->core.r[reg]=(uint8_t)value;
    else if(reg==32){cpu->core.sreg=(uint8_t)value;cpu->core.irq_delay=0;}
    else if(reg==33){if(value>UINT16_MAX)return -ERANGE;cpu->core.sp=(uint16_t)value;}
    else if(reg==34){if(value>=32768 || value%2)return -ERANGE;cpu->core.pc=(uint16_t)(value/2);}
    else return -EINVAL;
    return 0;
}
static int debug_cpu(LqCpu *cpu,uint32_t address,void *buffer,size_t size,bool write)
{
    int status=guard(cpu);if(status)return status;
    if(!buffer || !size || (uint64_t)size>UINT64_C(0x100000000)-address)return -EINVAL;
    if(write && (cpu->planning || cpu->core.skip_cycles))return -EBUSY;
    uint8_t *target=NULL;
    if(cpu->flash && address<32768 && size<=32768-address)target=cpu->flash+address;
    else if(cpu->ram && address>=DATA_TAG+0x100 && (uint64_t)address+size<=DATA_TAG+0x100+cpu->profile->sram_bytes)
        target=cpu->ram+(address-DATA_TAG-0x100);
    if(!target)return -ENOTSUP;
    if(overlap(buffer,size,cpu,sizeof(*cpu)))return -EINVAL;
    if(write)memmove(target,buffer,size);else memmove(buffer,target,size);return 0;
}
static int break_cpu(LqCpu *cpu,uint32_t address,bool on)
{
    int status=guard(cpu);if(status)return status;
    if(cpu->planning)return -EBUSY;
    if(address>=32768 || address%2)return -EINVAL;
    for(unsigned i=0;i<cpu->break_count;++i)if(cpu->breaks[i]==address){
        if(!on)cpu->breaks[i]=cpu->breaks[--cpu->break_count];
        return 0;
    }
    if(!on)return 0;
    if(cpu->break_count==BREAK_LIMIT)return -ENOSPC;
    cpu->breaks[cpu->break_count++]=address;return 0;
}
static int watch_cpu(LqCpu *cpu,uint32_t address,uint32_t size,unsigned access,bool on)
{(void)address;(void)size;(void)access;(void)on;const int status=guard(cpu);return status?status:-ENOTSUP;}
static int invalidate_cpu(LqCpu *cpu,uint32_t address,size_t size)
{
    const int status=guard(cpu);if(status)return status;
    if(cpu->planning)return -EBUSY;
    return address<32768 && size && size<=32768-address?0:-EINVAL;
}
static int save_cpu(LqCpu *cpu,void *buffer,size_t size,size_t *needed)
{(void)buffer;(void)size;(void)needed;const int status=guard(cpu);return status?status:-ENOTSUP;}
static int load_cpu(LqCpu *cpu,const void *buffer,size_t size)
{(void)buffer;(void)size;const int status=guard(cpu);return status?status:-ENOTSUP;}
static int idle_cpu(LqCpu *cpu,uint64_t budget,LqCpuIdleResult *out)
{(void)budget;(void)out;const int status=guard(cpu);return status?status:-ENOTSUP;}
static const char *const models[]={"atmega328p","atmega32u4",NULL};
static int begin_step_common(LqCpu *cpu,LqCpuStepPlan *out,bool phases)
{
    int status=guard(cpu);if(status)return status;
    if(!out)return -EINVAL;
    if(!cpu->initialized || cpu->planning)return -EBUSY;
    if(cpu->failed)return -EIO;
    if(cpu->next_token==UINT64_MAX)return -ERANGE;
    LqAvrPrototype prepared=cpu->core;prepared.irq_pending|=cpu->levels;
    unsigned cycles=0;bool stopped=peek(&cpu->exit_requested)!=0;
    for(unsigned i=0;i<cpu->break_count;++i)if(cpu->breaks[i]==2u*prepared.pc)stopped=true;
    const unsigned opcode=cpu->flash[2u*prepared.pc]|((unsigned)cpu->flash[2u*prepared.pc+1]<<8);
    const bool irq_admitted=!prepared.skip_cycles && prepared.irq_pending && (prepared.sreg&0x80) && !prepared.irq_delay;
    if(!stopped && !phases && !irq_admitted && (prepared.skip_cycles || (opcode&0xfd00)==0x9900))return -ENOTSUP;
    if(!stopped){status=lq_avr_prototype_next_cycles(&prepared,cpu->flash,cpu->profile->flash_bytes,&cycles);if(status)return status;}
    if(prepared.cycles>UINT64_MAX-cycles)return -ERANGE;
    const LqCpuStepPlan plan={cpu->next_token+1,prepared.cycles,cycles,2u*prepared.pc};
    cpu->prepared=prepared;cpu->plan=plan;cpu->next_token=plan.token;cpu->planning=true;*out=plan;return 0;
}
static int begin_step(LqCpu *cpu,LqCpuStepPlan *out){return begin_step_common(cpu,out,false);}
static int begin_phase(LqCpu *cpu,LqCpuStepPlan *out){return begin_step_common(cpu,out,true);}
static int cancel_step(LqCpu *cpu,uint64_t token)
{
    const int status=guard(cpu);if(status)return status;
    if(!cpu->planning || token!=cpu->plan.token)return -EINVAL;
    cpu->planning=false;cpu->core.irq_pending=cpu->levels;return 0;
}
static int finish_step(LqCpu *cpu,uint64_t token,LqCpuCheckedRun *out)
{
    int status=guard(cpu);if(status)return status;
    if(!out)return -EINVAL;
    if(!cpu->planning || token!=cpu->plan.token)return -EINVAL;
    const LqCpuStepPlan plan=cpu->plan;
    if(!plan.cycles || peek(&cpu->exit_requested)){
        cpu->planning=false;cpu->core.irq_pending=cpu->levels;return run_cpu(cpu,0,out);
    }
    LqAvrPrototype candidate=cpu->prepared;unsigned used=0;
    uint32_t accepted_irq=LQ_CPU_STEP_NO_IRQ;
    if(!candidate.skip_cycles && candidate.irq_pending && (candidate.sreg&0x80) && !candidate.irq_delay){
        accepted_irq=0;while(!(candidate.irq_pending&(UINT64_C(1)<<accepted_irq)))++accepted_irq;
    }
    cpu->busy=true;
    status=lq_avr_prototype_step(&candidate,cpu->flash,cpu->profile->flash_bytes,plan.cycles,&used);
    cpu->busy=false;cpu->planning=false;
    LqCpuCheckedRun answer={0};answer.has_stop=true;
    if(!status){
        answer.result.cycles=candidate.cycles-plan.start_cycles;
        answer.result.instructions=candidate.instructions-cpu->prepared.instructions;
        const bool requested=take(&cpu->exit_requested)!=0;
        answer.result.stop=candidate.io_events!=cpu->prepared.io_events || requested?LQ_STOP_EXIT:LQ_STOP_BUDGET;
        cpu->core=candidate;cpu->core.irq_pending=cpu->levels;
        if(used!=plan.cycles)status=-EIO;
        if(!status){cpu->completed_token=token;cpu->completed_irq=accepted_irq;}
    }
    if(status){answer.has_stop=false;answer.native_service=status;cpu->failed=true;status=LQ_CPU_RUN_SERVICE;}
    answer.result.pc=2u*cpu->core.pc;*out=answer;return status;
}
const LqCpuStepApi *lq_cpu_step_api(const char *engine,uint32_t version)
{
    static const LqCpuStepApi api={LQ_CPU_STEP_API_VERSION,sizeof(LqCpuStepApi),begin_step,finish_step,cancel_step};
    static const LqCpuStepApi phases={LQ_CPU_STEP_PHASE_API_VERSION,sizeof(LqCpuStepApi),begin_phase,finish_step,cancel_step};
    if(!engine || strcmp(engine,"avr-experimental"))return NULL;
    return version==LQ_CPU_STEP_API_VERSION?&api:version==LQ_CPU_STEP_PHASE_API_VERSION?&phases:NULL;
}
static int completed_irq(LqCpu *cpu,uint64_t token,uint32_t *line)
{
    const int status=guard(cpu);if(status)return status;
    if(!line || !token)return -EINVAL;
    if(token!=cpu->completed_token)return -ENOENT;
    *line=cpu->completed_irq;return 0;
}
const LqCpuStepEventsApi *lq_cpu_step_events_api(const char *engine,uint32_t version)
{
    static const LqCpuStepEventsApi api={LQ_CPU_STEP_EVENTS_API_VERSION,sizeof(LqCpuStepEventsApi),completed_irq};
    return engine && !strcmp(engine,"avr-experimental") && version==LQ_CPU_STEP_EVENTS_API_VERSION?&api:NULL;
}
const LqCpuEngineChecked lq_cpu_engine_avr_checked={
    .api_version=LQ_CPU_CHECKED_API_VERSION,.name="avr-experimental",.models=models,
    .cycles_per_instruction_exact=false,.exclusive_native_runtime=false,
    .create=create_cpu,.start=start_cpu,.close=close_cpu,.reset=reset_cpu,.map=map_cpu,.run=run_cpu,
    .request_exit=exit_cpu,.set_irq=irq_cpu,.cycles=cycles_cpu,.get_reg=get_cpu,.set_reg=set_cpu,
    .debug_access=debug_cpu,.breakpoint=break_cpu,.watchpoint=watch_cpu,.invalidate=invalidate_cpu,
    .save=save_cpu,.load=load_cpu,.idle=idle_cpu,
};
