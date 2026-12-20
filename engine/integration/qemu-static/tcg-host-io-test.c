/* Real Thumb accesses through the public LqCpuHost callbacks.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "qemu/main-loop.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "host_io.h"

#define BASE 0x20001000u
#define IO 0x60000000u
static unsigned checks,calls,phase,event,reads,writes,exits;
static uint64_t delivered,cycle_origin,maximum_granted;
static bool initialized,ready,done,warmed,zero_checked,overflow_checked;
static unsigned control;
static bool shifted;
static uint64_t retracted_total, maximum_retracted;
static unsigned bounded_calls, retracted_slices;
static LqTcgHostIo bridge;
static LqTcgHostRegion regions[2];
static MemoryRegion mappings[2];
static const uint64_t ticks[]={1,3,4,5,6,7,8};
static const unsigned offsets[]={0,0,4,4,6,6,0};
static const unsigned sizes[]={4,4,1,1,2,2,4};
#define CHECK(x) do { if(!(x)){fprintf(stderr,"TCG host IO check %d: %s\n",__LINE__,#x);abort();}++checks;}while(0)
int __real_tcg_cpu_exec(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);
bool __real_lq_tcg_host_run_prepared(LqTcgHostIo *,uint64_t,int(*)(CPUState *),LqTcgPreparedResult *);
bool __wrap_lq_tcg_host_run_prepared(LqTcgHostIo *,uint64_t,int(*)(CPUState *),LqTcgPreparedResult *);
bool __real_lq_tcg_request_exit(CPUState *);
bool __wrap_lq_tcg_request_exit(CPUState *);
bool __real_lq_tcg_host_region_init(LqTcgHostRegion *,LqTcgHostIo *,uint32_t,uint32_t,unsigned);
bool __wrap_lq_tcg_host_region_init(LqTcgHostRegion *,LqTcgHostIo *,uint32_t,uint32_t,unsigned);
bool __real_lq_tcg_run_prepared_retractable(CPUState *,uint64_t,int(*)(CPUState *),const uint64_t *,LqTcgPreparedResult *);
bool __wrap_lq_tcg_run_prepared_retractable(CPUState *,uint64_t,int(*)(CPUState *),const uint64_t *,LqTcgPreparedResult *);
bool __wrap_lq_tcg_run_prepared_retractable(CPUState *cpu,uint64_t limit,int(*execute)(CPUState *),const uint64_t *removed,LqTcgPreparedResult *result)
{
    bool ok=__real_lq_tcg_run_prepared_retractable(cpu,limit,execute,removed,result);
    if(ok && control==5 && result->retracted) {
        result->slots+=result->retracted;
        puts("TCG host IO fault: unused allowance counted as elapsed");fflush(stdout);
    }
    return ok;
}

bool __wrap_lq_tcg_host_run_prepared(LqTcgHostIo *io,uint64_t limit,int(*execute)(CPUState *),LqTcgPreparedResult *result)
{
    if(control==1&&limit&&io&&io->cycles!=UINT64_MAX&&!bql_locked()&&!shifted) {
        ++io->cycles;shifted=true;puts("TCG host IO fault: local cycle shifted");fflush(stdout);
    }
    return __real_lq_tcg_host_run_prepared(io,limit,execute,result);
}
bool __wrap_lq_tcg_request_exit(CPUState *cpu)
{
    if(control==2) {puts("TCG host IO fault: callback exit discarded");fflush(stdout);return true;}
    return __real_lq_tcg_request_exit(cpu);
}
bool __wrap_lq_tcg_host_region_init(LqTcgHostRegion *region,LqTcgHostIo *io,uint32_t base,uint32_t size,unsigned access)
{
    bool ok=__real_lq_tcg_host_region_init(region,io,base,size,access);
    if(ok&&control==3) {region->base+=4;puts("TCG host IO fault: absolute address shifted");fflush(stdout);}
    return ok;
}

static void check_access(uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *result,bool write)
{
    CHECK(event<7);
    CHECK(address==IO+(phase%2)*0x1000+offsets[event]&&size==sizes[event]);
    CHECK(cycle==cycle_origin+ticks[event]);
    CHECK(!result->exit&&!result->repeatable&&!result->holds_until);
    CHECK(write==(event==0||event==2||event==4));
    result->repeatable=true;result->holds_until=UINT64_MAX;
    result->exit=(phase==0&&event==0)||(phase==1&&event==1);
    if(control>=4) {
        uint64_t remaining=bridge.cpu->neg.icount_decr.u16.low+(uint64_t)bridge.cpu->icount_extra;
        uint64_t removed=bridge.retracted;
        CHECK(lq_tcg_host_io_limit_remaining(&bridge,UINT64_MAX));
        CHECK(remaining==bridge.cpu->neg.icount_decr.u16.low+(uint64_t)bridge.cpu->icount_extra && removed==bridge.retracted);
        if((phase==0&&event==0)||(phase==3&&(event==0||event==2||event==3))) {
            uint64_t bound=phase==0 ? 1 : event==0 ? 4 : event==2 ? 0 : 1;
            if(phase==0) {
                CHECK(lq_tcg_request_exit(bridge.cpu));
                CHECK(bridge.cpu->exit_request && bridge.cpu->neg.icount_decr.u16.high);
            }
            uint16_t high=bridge.cpu->neg.icount_decr.u16.high;
            CHECK(lq_tcg_host_io_limit_remaining(&bridge,bound));++bounded_calls;
            CHECK(bridge.cpu->neg.icount_decr.u16.high==high);
            CHECK(bridge.cpu->neg.icount_decr.u16.low+(uint64_t)bridge.cpu->icount_extra==MIN(bound,remaining));
        }
    }
    printf("TCG host IO event: phase=%u event=%u address=%u size=%u cycle=%" PRIu64 " write=%u exit=%u\n",
           phase,event,address,size,cycle,write,result->exit);
    ++event;fflush(stdout);
}
static uint32_t read_host(void *opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    CHECK(opaque==&bridge);check_access(address,size,cycle,result,false);++reads;
    return size==4 ? 7 : 8;
}
static void write_host(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    CHECK(opaque==&bridge);CHECK(value==(event==0 ? 7 : 8));
    check_access(address,size,cycle,result,true);++writes;
}
static void initial(CPUState *cpu)
{
    LqCpuHost host={&bridge,read_host,write_host};
    CHECK(!lq_tcg_host_io_init(NULL,cpu,&host));
    CHECK(!lq_tcg_host_io_init(&bridge,NULL,&host));
    CHECK(!lq_tcg_host_io_init(&bridge,cpu,NULL));
    LqCpuHost invalid=host;invalid.mmio_write=NULL;
    CHECK(!lq_tcg_host_io_init(&bridge,cpu,&invalid));
    CHECK(lq_tcg_host_io_init(&bridge,cpu,&host));
    LqTcgHostIo preserved=bridge;
    CHECK(!lq_tcg_host_io_limit_remaining(NULL,1));
    CHECK(!lq_tcg_host_io_limit_remaining(&bridge,1));
    CHECK(!memcmp(&preserved,&bridge,sizeof(bridge)));
    CHECK(!lq_tcg_host_region_init(&regions[0],&bridge,IO,0,3));
    CHECK(!lq_tcg_host_region_init(&regions[0],&bridge,UINT32_MAX,2,3));
    CHECK(!lq_tcg_host_region_init(&regions[0],&bridge,IO,4096,4));
    CHECK(!lq_tcg_host_region_init(&regions[0],&bridge,IO,4096,0));
    for(unsigned i=0;i<2;++i) CHECK(lq_tcg_host_region_init(&regions[i],&bridge,IO+i*0x1000,4096,3));
    uint64_t value=UINT64_MAX;
    CHECK(lq_tcg_host_region_ops.read_with_attrs(&regions[0],0,&value,4,MEMTXATTRS_UNSPECIFIED)==MEMTX_ERROR);
    CHECK(lq_tcg_host_region_ops.write_with_attrs(&regions[0],0,7,4,MEMTXATTRS_UNSPECIFIED)==MEMTX_ERROR);
    CHECK(value==UINT64_MAX&&!reads&&!writes);
    LqTcgPreparedResult result={11,22,-33};
    CHECK(!lq_tcg_host_run_prepared(&bridge,1,__real_tcg_cpu_exec,&result));
    CHECK(result.granted==11&&result.slots==22&&result.exception==-33&&!bridge.cycles&&!bridge.active);
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    CHECK(++calls<1000);
    bql_lock();
    if(!initialized){initial(cpu);initialized=true;}
    CPUARMState *env=&ARM_CPU(cpu)->env;
    if(!ready) {
        env->regs[15]=phase==3&&!warmed ? BASE+18 : BASE;
        env->regs[0]=env->regs[2]=env->regs[3]=env->regs[4]=env->regs[5]=0;
        env->regs[1]=IO+(phase%2)*0x1000;ready=true;
    }
    bql_unlock();
    LqTcgPreparedResult result;
    if(!zero_checked) {
        CHECK(lq_tcg_host_run_prepared(&bridge,0,__real_tcg_cpu_exec,&result));
        CHECK(!result.granted&&!result.slots&&!bridge.cycles&&!reads&&!writes);
        zero_checked=true;return result.exception;
    }
    if(!overflow_checked&&cpu->icount_budget>0) {
        bridge.cycles=UINT64_MAX;result=(LqTcgPreparedResult){11,22,-33};
        CHECK(!lq_tcg_host_run_prepared(&bridge,1,__real_tcg_cpu_exec,&result));
        CHECK(result.granted==11&&result.slots==22&&result.exception==-33&&bridge.cycles==UINT64_MAX);
        bridge.cycles=0;overflow_checked=true;
    }
    bool warming=phase==3&&!warmed;
    uint64_t target=warming ? 70001 : 9;
    uint64_t budget=phase==2 ? 1 : target-delivered;
    if(control>=4 && phase==0 && !event) budget=70001;
    CHECK(lq_tcg_host_run_prepared(&bridge,budget,__real_tcg_cpu_exec,&result));
    maximum_granted=MAX(maximum_granted,result.granted);
    retracted_total+=result.retracted;maximum_retracted=MAX(maximum_retracted,result.retracted);
    if(result.retracted) ++retracted_slices;
    delivered+=result.slots;CHECK(delivered<=target&&result.granted<=budget);
    CHECK(bridge.cycles==cycle_origin+delivered&&!bridge.active&&!bridge.granted);
    if(bridge.mmio_exit) {
        CHECK((phase==0&&delivered==2&&env->regs[15]==BASE+4&&env->regs[0]==7)||
              (phase==1&&delivered==4&&env->regs[15]==BASE+8&&env->regs[2]==7));
        CHECK(result.exception==EXCP_INTERRUPT);++exits;
    }
    if(delivered==target&&warming) {
        CHECK(!event&&maximum_granted>=65536&&bridge.cycles==70028);
        puts("TCG host IO refill: slots=70001 callbacks=0");
        warmed=true;ready=false;delivered=0;cycle_origin=bridge.cycles;
    } else if(delivered==target) {
        CHECK(event==7&&env->regs[15]==BASE+18&&env->regs[0]==8&&env->regs[2]==7&&
              env->regs[3]==8&&env->regs[4]==8&&env->regs[5]==7);
        printf("TCG host IO phase: phase=%u cycles=%" PRIu64 " reads=%u writes=%u exits=%u\n",phase,bridge.cycles,reads,writes,exits);
        event=0;delivered=0;ready=false;cycle_origin=bridge.cycles;
        if(++phase==4) {
            CHECK(reads==16&&writes==12&&exits==2&&bridge.cycles==70037);
            if(control>=4) {
                CHECK(bounded_calls==4 && retracted_slices==3 && maximum_retracted>=65536);
                printf("TCG host IO retraction: calls=%u slices=%u removed=%" PRIu64 " large=1\n",bounded_calls,retracted_slices,retracted_total);
            }
            done=true;bql_lock();qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);bql_unlock();
        }
    }
    fflush(stdout);return result.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();qemu_cleanup(status);CHECK(done);
    printf("TCG host IO: checks=%u phases=4 cycles=70037 events=28 exits=2 split=1 hints_uncached=1 refill=70001\n",checks);return status;
}
int(*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu&&!CPU_NEXT(first_cpu));
    const char *mode=getenv("LQEMU_TCG_HOST_IO_CONTROL");
    control=mode&&!strcmp(mode,"cycle-shift") ? 1 : mode&&!strcmp(mode,"no-exit") ? 2 : mode&&!strcmp(mode,"wrong-base") ? 3 : mode&&!strcmp(mode,"retract") ? 4 : mode&&!strcmp(mode,"retract-count-unused") ? 5 : 0;
    LqCpuHost host={&bridge,read_host,write_host};
    CHECK(!lq_tcg_host_io_init(&bridge,first_cpu,&host));
    static const uint8_t code[]={7,0x20,8,0x60,1,0x30,0x0a,0x68,8,0x71,0x0b,0x79,0xc8,0x80,0xcc,0x88,0x0d,0x68,0xfe,0xe7};
    CHECK(address_space_write(&address_space_memory,BASE,MEMTXATTRS_UNSPECIFIED,code,sizeof(code))==MEMTX_OK);
    for(unsigned i=0;i<2;++i) {
        MemoryRegionSection section=memory_region_find(get_system_memory(),IO+i*0x1000,4096);
        CHECK(!section.mr);
        memory_region_init_io(&mappings[i],NULL,&lq_tcg_host_region_ops,&regions[i],"tcg-host-io",4096);
        memory_region_add_subregion(get_system_memory(),IO+i*0x1000,&mappings[i]);
    }
    ARM_CPU(first_cpu)->env.thumb=1;
    vm_start();return qemu_default_main();
}
