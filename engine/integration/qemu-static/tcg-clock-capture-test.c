/* Read exact native CPU/global clocks after real execution and halt boundaries.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include <math.h>
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "qemu/main-loop.h"
#include "qemu/thread.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "clock_capture.h"
#include "clock_wire.h"
#include "arm_reset.h"

#define BASE 0x20001000u
#define SP 0x2001f000u
static LqTcgHostIo bridge;
static LqTcgArmRunner runner;
static unsigned checks,phase,calls,control;
static bool initialized,ready,done;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"TCG clock sample check %d: %s\n",__LINE__,#x);abort();}++checks;}while(0)
int __real_tcg_cpu_exec(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);
int __real_lq_tcg_clock_capture(CPUState *,LqTcgClockSample *);
int __wrap_lq_tcg_clock_capture(CPUState *,LqTcgClockSample *);
int __real_lq_tcg_clock_decode(const void *,size_t,LqTcgClockSample *);
int __wrap_lq_tcg_clock_decode(const void *,size_t,LqTcgClockSample *);
int __wrap_lq_tcg_clock_decode(const void *buf,size_t size,LqTcgClockSample *out)
{
    int status=__real_lq_tcg_clock_decode(buf,size,out);
    if (!status && control==4) {out->own=out->global;out->legacy_own_ns=out->legacy_global_ns;}
    if (!status && control==5) {
        out->own.phase=out->global.phase=0;
        out->legacy_own_ns=floor(out->legacy_own_ns);out->legacy_global_ns=floor(out->legacy_global_ns);
    }
    if (status && control==6 && out) memset(out,0,sizeof(*out));
    return status;
}
int __wrap_lq_tcg_clock_capture(CPUState *cpu,LqTcgClockSample *out)
{
    int status=__real_lq_tcg_clock_capture(cpu,out);
    if (!status && control==1) {
        out->legacy_own_ns=out->legacy_global_ns;out->own=out->global;
    } else if (!status && control==2) {
        out->own.phase=0;out->global.phase=0;
        out->legacy_own_ns=floor(out->legacy_own_ns);out->legacy_global_ns=floor(out->legacy_global_ns);
    } else if (status && out && control==3) memset(out,0,sizeof(*out));
    return status;
}
static uint32_t read_host(void *o,uint32_t a,unsigned s,uint64_t c,LqMmioResult *r){CHECK(false);return 0;}
static void write_host(void *o,uint32_t a,uint32_t v,unsigned s,uint64_t c,LqMmioResult *r){CHECK(false);}
static void refusal(CPUState *cpu,int expected)
{
    LqTcgClockSample out,before;memset(&out,0xa5,sizeof(out));memcpy(&before,&out,sizeof(out));
    CHECK(lq_tcg_clock_capture(cpu,&out)==expected);
    CHECK(!memcmp(&out,&before,sizeof(out)));
}
static void *foreign_sample(void *opaque){refusal(opaque,-EINVAL);return NULL;}
static uint64_t bits(double value){uint64_t result;memcpy(&result,&value,sizeof(result));return result;}
#ifdef LQ_TCG_CLOCK_RESTORE_TEST
#include "tcg-clock-restore-cases.inc"
#endif
static void wire_refusal(const void *buf,size_t size,int expected)
{
    LqTcgClockSample out,before;
    memset(&out,0xa5,sizeof(out));memcpy(&before,&out,sizeof(out));
    CHECK(lq_tcg_clock_decode(buf,size,&out)==expected);
    if(memcmp(&out,&before,sizeof(out))) {puts("TCG clock wire refusal output modified");fflush(stdout);}
    CHECK(!memcmp(&out,&before,sizeof(out)));
}
static void check_wire(const LqTcgClockSample *sample)
{
    uint8_t wire[LQ_TCG_CLOCK_WIRE_SIZE+1],again[LQ_TCG_CLOCK_WIRE_SIZE+1],before[sizeof(again)];
    memset(wire,0xa5,sizeof(wire));
    CHECK(lq_tcg_clock_encode(sample,wire,LQ_TCG_CLOCK_WIRE_SIZE)==0);
    CHECK(wire[LQ_TCG_CLOCK_WIRE_SIZE]==0xa5);
    for(size_t n=0;n<LQ_TCG_CLOCK_WIRE_SIZE;++n) wire_refusal(wire,n,-EBADMSG);
    wire_refusal(wire,sizeof(wire),-EBADMSG);wire_refusal(NULL,LQ_TCG_CLOCK_WIRE_SIZE,-EINVAL);
    CHECK(lq_tcg_clock_decode(wire,LQ_TCG_CLOCK_WIRE_SIZE,NULL)==-EINVAL);
    for(unsigned i=0;i<LQ_TCG_CLOCK_WIRE_SIZE;++i) {
        if((i>=4 && i<8) || i>=112) {wire[i]=1;wire_refusal(wire,LQ_TCG_CLOCK_WIRE_SIZE,-EBADMSG);wire[i]=0;}
    }
    memset(again,0xa5,sizeof(again));memcpy(before,again,sizeof(before));
    CHECK(lq_tcg_clock_encode(NULL,again,LQ_TCG_CLOCK_WIRE_SIZE)==-EINVAL);
    CHECK(lq_tcg_clock_encode(sample,NULL,LQ_TCG_CLOCK_WIRE_SIZE)==-EINVAL);
    CHECK(lq_tcg_clock_encode(sample,again,LQ_TCG_CLOCK_WIRE_SIZE-1)==-EINVAL);
    CHECK(lq_tcg_clock_encode(sample,again,LQ_TCG_CLOCK_WIRE_SIZE+1)==-EINVAL);
    LqTcgClockSample invalid=*sample;invalid.mode=99;
    CHECK(lq_tcg_clock_encode(&invalid,again,LQ_TCG_CLOCK_WIRE_SIZE)==-EPROTONOSUPPORT);
    invalid=*sample;invalid.reported_global_ns^=1;
    CHECK(lq_tcg_clock_encode(&invalid,again,LQ_TCG_CLOCK_WIRE_SIZE)==-EBADMSG);
    CHECK(!memcmp(again,before,sizeof(again)));
    LqTcgClockSample out;
    CHECK(lq_tcg_clock_decode(wire,LQ_TCG_CLOCK_WIRE_SIZE,&out)==0);
    CHECK(lq_tcg_clock_encode(&out,again,LQ_TCG_CLOCK_WIRE_SIZE)==0);
    if(memcmp(wire,again,LQ_TCG_CLOCK_WIRE_SIZE)) {printf("TCG clock wire mismatch: phase=%u\n",phase);fflush(stdout);}
    CHECK(!memcmp(wire,again,LQ_TCG_CLOCK_WIRE_SIZE));
    CHECK(again[LQ_TCG_CLOCK_WIRE_SIZE]==0xa5);
    printf("TCG clock wire row: phase=%u hex=",phase);
    for(unsigned i=0;i<LQ_TCG_CLOCK_WIRE_SIZE;++i) printf("%02x",wire[i]);
    puts("");fflush(stdout);
}
static void sample(CPUState *cpu)
{
    int64_t budget=cpu->icount_budget,extra=cpu->icount_extra;
    uint16_t low=cpu->neg.icount_decr.u16.low;
    uint64_t raw=icount_get_raw(); int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    uint32_t pc=ARM_CPU(cpu)->env.regs[15]; bool halted=cpu->halted;
    refusal(NULL,-EINVAL);CHECK(lq_tcg_clock_capture(cpu,NULL)==-EINVAL);
    cpu->icount_budget++;refusal(cpu,-EINVAL);cpu->icount_budget=budget;
    int index=cpu->cpu_index;cpu->cpu_index=8;refusal(cpu,-ENOTSUP);cpu->cpu_index=index;
    qatomic_set(&cpu->running,true);refusal(cpu,-EINVAL);qatomic_set(&cpu->running,false);
    bql_unlock();refusal(cpu,-EINVAL);bql_lock();
    LqTcgClockSample out;CHECK(lq_tcg_clock_capture(cpu,&out)==0);
    printf("TCG clock sample inspection: phase=%u mode=%u own=%.12f global=%.12f own_ps=%" PRId64 " global_ps=%" PRId64 "\n",phase,out.mode,out.legacy_own_ns,out.legacy_global_ns,out.own.now_ps,out.global.now_ps);fflush(stdout);
    CHECK(out.bias_ns==0 && out.reported_global_ns==now);
    if (out.mode==LQ_TCG_CLOCK_RATIONAL) {
        static const int64_t own[]={125000,126000,188500,251000};
        static const int64_t global[]={125000,126000,126000,188500};
        CHECK(out.own.now_ps==own[phase] && out.global.now_ps==global[phase]);
        CHECK(out.own.phase==(phase==1 ? 124969000 : 0) && out.global.phase==(phase==1 ? 124969000 : 0));
        CHECK(out.own.hz==(phase==1 ? 499875031 : 1) && out.own.period_num==(phase==1 ? 500000000000ULL : 62500));
    } else {
        CHECK(out.mode==LQ_TCG_CLOCK_LEGACY);
        static const double own[]={125,126.00025,188.50025,251.00025};
        static const double global[]={125,126.00025,126.00025,188.50025};
        CHECK(fabs(out.legacy_own_ns-own[phase])<1e-9 && fabs(out.legacy_global_ns-global[phase])<1e-9);
        CHECK(out.legacy_period_ps==(phase==1 ? 1000.25 : 62500));
    }
    CHECK(raw==(uint64_t)icount_get_raw() && now==qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    CHECK(budget==cpu->icount_budget && extra==cpu->icount_extra && low==cpu->neg.icount_decr.u16.low);
    CHECK(pc==ARM_CPU(cpu)->env.regs[15] && halted==cpu->halted);
    check_wire(&out);
#ifdef LQ_TCG_CLOCK_RESTORE_TEST
    check_restore(cpu,&out);
#endif
    printf("TCG clock sample row: phase=%u mode=%u raw=%" PRIu64 " global_ns=%" PRId64 " own_bits=%" PRIu64 " global_bits=%" PRIu64 " period_bits=%" PRIu64 " own_ps=%" PRId64 " own_phase=%" PRIu64 " global_ps=%" PRId64 " global_phase=%" PRIu64 " numerator=%" PRIu64 " denominator=%" PRIu64 " halted=%u\n",
        phase,out.mode,raw,now,bits(out.legacy_own_ns),bits(out.legacy_global_ns),bits(out.legacy_period_ps),out.own.now_ps,out.own.phase,out.global.now_ps,out.global.phase,out.own.period_num,out.own.hz,halted);fflush(stdout);
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(done) {
        return EXCP_INTERRUPT;
    }
    CHECK(++calls<1000);
    bql_lock();
    if(!initialized){
        LqCpuHost host={NULL,read_host,write_host};CHECK(lq_tcg_host_io_init(&bridge,cpu,&host));
        CHECK(lq_tcg_arm_runner_init(&runner,&bridge)==0);ARM_CPU(cpu)->env.regs[15]=BASE;
        QemuThread t;qemu_thread_create(&t,"clock-foreign",foreign_sample,cpu,QEMU_THREAD_JOINABLE);CHECK(qemu_thread_join(&t)==NULL);initialized=true;
    }
    if(!ready){
        if(phase==1)icount_set_ps_per_inst(1000.25);
        if(phase==2){icount_set_ps_per_inst(62500);ARM_CPU(cpu)->env.regs[15]=BASE+0x20;}
        ready=true;
    }
    bql_unlock();
    LqTcgArmRunResult result;CHECK(lq_tcg_arm_run_resolved(&runner,phase==0 ? 2 : phase==3 ? 8 : 1,__real_tcg_cpu_exec,&result)==0);
    bql_lock();CHECK(result.result.stop==(phase<2 ? LQ_STOP_BUDGET : phase==2 ? LQ_STOP_SLEEP : LQ_STOP_FAULT));
    sample(cpu);++phase;ready=false;
    if(phase==3){
        CHECK(lq_tcg_arm_reset(&runner,LQ_RESET_SYSTEM)==0);ARM_CPU(cpu)->env.regs[15]=BASE+0x40;
        uint8_t value[4];stl_le_p(value,0x61000000);
        CHECK(address_space_write(cpu_get_address_space(cpu,0),0xe000ed08,MEMTXATTRS_UNSPECIFIED,value,4)==MEMTX_OK);
    }
    if(phase==4){done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);}
    bql_unlock();return result.native.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();CHECK(done && (uint64_t)icount_get_raw()==5);qemu_cleanup(status);
    printf("TCG clock capture: checks=%u phases=4 own_global_gap=1 fraction=1 unchanged=1\n",checks);return status;
}
int (*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu&&!CPU_NEXT(first_cpu));
    const char *mode=getenv("LQEMU_TCG_CLOCK_CONTROL");control=mode&&!strcmp(mode,"global-as-own") ? 1 : mode&&!strcmp(mode,"drop-fraction") ? 2 : mode&&!strcmp(mode,"error-output") ? 3 :
        mode&&!strcmp(mode,"wire-own") ? 4 : mode&&!strcmp(mode,"wire-fraction") ? 5 : mode&&!strcmp(mode,"wire-output") ? 6 : 0;
    const uint8_t code[]={7,0x20,1,0x30,0xfe,0xe7},wfi[]={0x30,0xbf},fault[]={0,0xde};
    CHECK(address_space_write(&address_space_memory,BASE,MEMTXATTRS_UNSPECIFIED,code,sizeof(code))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x20,MEMTXATTRS_UNSPECIFIED,wfi,sizeof(wfi))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x40,MEMTXATTRS_UNSPECIFIED,fault,sizeof(fault))==MEMTX_OK);
    uint8_t vectors[16]={0};stl_le_p(vectors,SP);stl_le_p(vectors+4,BASE|1);
    CHECK(address_space_write_rom(cpu_get_address_space(first_cpu,0),0,MEMTXATTRS_UNSPECIFIED,vectors,sizeof(vectors))==MEMTX_OK);
    ARM_CPU(first_cpu)->env.thumb=1;vm_start();return qemu_default_main();
}
