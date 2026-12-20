/* Owner-only native clock restore and independent-oracle vectors. Fixture only.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "clock_restore.h"
static unsigned restore_control, translate_rows;
int __real_lq_tcg_clock_restore(CPUState *,const LqTcgClockSample *,bool);
int __wrap_lq_tcg_clock_restore(CPUState *,const LqTcgClockSample *,bool);
int __real_lq_tcg_clock_translate(const LqTcgClockSample *,const LqTcgClockSample *,LqTcgClockSample *);
int __wrap_lq_tcg_clock_translate(const LqTcgClockSample *,const LqTcgClockSample *,LqTcgClockSample *);
int __wrap_lq_tcg_clock_restore(CPUState *cpu,const LqTcgClockSample *saved,bool apply)
{
    if(restore_control==1 && apply) return __real_lq_tcg_clock_restore(cpu,saved,false);
    if(restore_control==3 && cpu && current_cpu!=cpu) return 0;
    return __real_lq_tcg_clock_restore(cpu,saved,apply);
}
int __wrap_lq_tcg_clock_translate(const LqTcgClockSample *saved,const LqTcgClockSample *current,LqTcgClockSample *out)
{
    int status=__real_lq_tcg_clock_translate(saved,current,out);
    if(!status && restore_control==2) {out->own.phase=0;out->legacy_own_ns=floor(out->legacy_own_ns);}
    if(status && out && restore_control==4) memset(out,0,sizeof(*out));
    return status;
}
static void translate_refusal(const LqTcgClockSample *saved,const LqTcgClockSample *current,int expected)
{
    LqTcgClockSample out,before;
    memset(&out,0xa5,sizeof(out));memcpy(&before,&out,sizeof(out));
    CHECK(lq_tcg_clock_translate(saved,current,&out)==expected);
    if(memcmp(&out,&before,sizeof(out))) {puts("TCG clock translate refusal output modified");fflush(stdout);}
    CHECK(!memcmp(&out,&before,sizeof(out)));
}
static void print_wire(const LqTcgClockSample *s)
{
    uint8_t wire[LQ_TCG_CLOCK_WIRE_SIZE];
    CHECK(lq_tcg_clock_encode(s,wire,sizeof(wire))==0);
    for(unsigned i=0;i<sizeof(wire);++i) printf("%02x",wire[i]);
}
static void translate_row(LqTcgClockSample saved,LqTcgClockSample current)
{
    LqTcgClockSample out,before;
    memset(&out,0xa5,sizeof(out));memcpy(&before,&out,sizeof(out));
    int status=lq_tcg_clock_translate(&saved,&current,&out);
    if(status) CHECK(!memcmp(&out,&before,sizeof(out)));
    printf("TCG clock translate row: case=%u status=%d saved=",translate_rows++,status);
    print_wire(&saved);printf(" current=");print_wire(&current);printf(" result=");
    if(status) printf("-");else print_wire(&out);
    puts("");fflush(stdout);
}
static LqTcgClockSample legacy(double own,double global,int64_t bias)
{
    return (LqTcgClockSample){.mode=LQ_TCG_CLOCK_LEGACY,.legacy_own_ns=own,
        .legacy_global_ns=global,.legacy_period_ps=62500,.bias_ns=bias,
        .reported_global_ns=(int64_t)global+bias};
}
static LqTcgClockSample rational(int64_t own,uint64_t op,int64_t global,uint64_t gp,uint64_t den)
{
    return (LqTcgClockSample){.mode=LQ_TCG_CLOCK_RATIONAL,.reported_global_ns=global/1000,
        .own={.now_ps=own,.phase=op,.hz=den,.period_num=den},
        .global={.now_ps=global,.phase=gp,.hz=den,.period_num=den}};
}
static unsigned next_value(unsigned *seed){*seed=*seed*1664525u+1013904223u;return *seed;}
static void translate_vectors(void)
{
    static const uint64_t values[]={0,1,2,UINT64_C(0x000fffffffffffff),UINT64_C(0x0010000000000000),
        UINT64_C(0x3ff0000000000000),UINT64_C(0x3ff0000000000001),UINT64_C(0x43dfffffffffffff),
        UINT64_C(0x43d0000000000000),UINT64_C(0x3cb0000000000000),UINT64_C(0x405f8004189374bc),
        UINT64_C(0x406790020c49ba5e),UINT64_C(0x3fefffffffffffff)};
    unsigned seed=0x1ac05;
    for(unsigned i=0;i<64;++i) {
        double own,old,now;uint64_t b=values[next_value(&seed)%G_N_ELEMENTS(values)];memcpy(&own,&b,8);
        b=values[next_value(&seed)%G_N_ELEMENTS(values)];memcpy(&old,&b,8);
        b=values[next_value(&seed)%G_N_ELEMENTS(values)];memcpy(&now,&b,8);
        if(now<old){double temp=now;now=old;old=temp;}
        translate_row(legacy(own,old,0),legacy(now,now,0));
    }
    static const int64_t times[]={0,1,999,1000,62500,125000,INT64_MAX-1,INT64_MAX-2,INT64_MAX/2};
    static const uint64_t denominators[]={1,4,499875031,UINT64_C(1000000000000000)};
    for(unsigned i=0;i<64;++i) {
        int64_t own=times[next_value(&seed)%G_N_ELEMENTS(times)],old=times[next_value(&seed)%G_N_ELEMENTS(times)],now=times[next_value(&seed)%G_N_ELEMENTS(times)];
        if(now<old){int64_t temp=now;now=old;old=temp;}
        uint64_t den=denominators[i%G_N_ELEMENTS(denominators)];
        uint64_t op=next_value(&seed)%den,gp=next_value(&seed)%den,np=next_value(&seed)%den;
        translate_row(rational(own,op,old,gp,den),rational(now,np,now,np,den));
    }
    translate_row(rational(0,3,1,0,4),rational(0,1,0,1,4)); /* phase carry rescues -1 ps */
    translate_row(rational(INT64_MAX-1,0,0,3,4),rational(1,0,1,0,4)); /* borrow rescues NEVER */
    translate_row(rational(0,0,0,1,4),rational(0,0,0,0,4)); /* negative fraction */
    translate_row(rational(INT64_MAX-2,3,0,0,4),rational(1,1,1,1,4)); /* carry into NEVER */
    translate_row(legacy(0x1p-53,0,0),legacy(1,1,0)); /* half ULP, even low endpoint */
    translate_row(legacy(0x1.8p-52,0,0),legacy(1,1,0)); /* half ULP, even high endpoint */
    translate_row(legacy(0x1p-1074,0x1p62,0),legacy(0x1p62,0x1p62,0));
    translate_row(legacy(1,1,0),legacy(0x1p-1074,0x1p-1074,1));
    translate_row(legacy(0,1,0),legacy(0,0,1));
    translate_row(legacy(0,100,0),legacy(100,100,0));
    translate_row(legacy(0,100.75,0),legacy(150.25,150.25,-50));
    printf("TCG clock translate vectors: rows=%u\n",translate_rows);fflush(stdout);
}
typedef struct ForeignRestore {CPUState *cpu;LqTcgClockSample saved;} ForeignRestore;
static void *foreign_restore(void *opaque)
{
    ForeignRestore *request=opaque;
    int status=lq_tcg_clock_restore(request->cpu,&request->saved,true);
    if(status!=-EINVAL) {puts("TCG clock restore foreign context accepted");fflush(stdout);}
    CHECK(status==-EINVAL);return NULL;
}
static void same_clock(const LqTcgClockSample *a,const LqTcgClockSample *b)
{
    uint8_t left[LQ_TCG_CLOCK_WIRE_SIZE],right[sizeof(left)];
    CHECK(lq_tcg_clock_encode(a,left,sizeof(left))==0);
    CHECK(lq_tcg_clock_encode(b,right,sizeof(right))==0);
    if(memcmp(left,right,sizeof(left))) {puts("TCG clock restore mismatch");fflush(stdout);}
    CHECK(!memcmp(left,right,sizeof(left)));
}
static void check_restore(CPUState *cpu,const LqTcgClockSample *original)
{
    static LqTcgClockSample first;
    if(!phase) {
        first=*original;
        const char *mode=getenv("LQEMU_TCG_RESTORE_CONTROL");
        restore_control=mode&&!strcmp(mode,"drop-apply") ? 1 : mode&&!strcmp(mode,"drop-phase") ? 2 :
            mode&&!strcmp(mode,"foreign") ? 3 : mode&&!strcmp(mode,"output") ? 4 : 0;
        translate_refusal(NULL,original,-EINVAL);translate_refusal(original,NULL,-EINVAL);
        CHECK(lq_tcg_clock_translate(original,original,NULL)==-EINVAL);
        LqTcgClockSample invalid=*original;invalid.mode=99;translate_refusal(&invalid,original,-EPROTONOSUPPORT);
        invalid=*original;
        if(invalid.mode==LQ_TCG_CLOCK_LEGACY) invalid.legacy_period_ps+=1;
        else {++invalid.own.period_num;++invalid.global.period_num;}
        translate_refusal(&invalid,original,-EXDEV);
        translate_vectors();
    }
    uint64_t raw=icount_get_raw();int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),budget=cpu->icount_budget,extra=cpu->icount_extra;
    uint16_t low=cpu->neg.icount_decr.u16.low;uint32_t pc=ARM_CPU(cpu)->env.regs[15];bool halted=cpu->halted;
    CHECK(lq_tcg_clock_restore(NULL,original,true)==-EINVAL);
    CHECK(lq_tcg_clock_restore(cpu,NULL,true)==-EINVAL);
    cpu->icount_budget++;CHECK(lq_tcg_clock_restore(cpu,original,true)==-EINVAL);cpu->icount_budget=budget;
    int index=cpu->cpu_index;cpu->cpu_index=8;CHECK(lq_tcg_clock_restore(cpu,original,true)==-ENOTSUP);cpu->cpu_index=index;
    qatomic_set(&cpu->running,true);CHECK(lq_tcg_clock_restore(cpu,original,true)==-EINVAL);qatomic_set(&cpu->running,false);
    bql_unlock();CHECK(lq_tcg_clock_restore(cpu,original,true)==-EINVAL);bql_lock();
    ForeignRestore request={cpu,*original};QemuThread thread;
    qemu_thread_create(&thread,"restore-foreign",foreign_restore,&request,QEMU_THREAD_JOINABLE);CHECK(qemu_thread_join(&thread)==NULL);
    LqTcgClockSample saved=*original,expected,actual,alias;
    if(saved.mode==LQ_TCG_CLOCK_LEGACY) saved.legacy_own_ns+=17.25;
    else {
        saved.own.now_ps+=17000;
        if(++saved.own.phase==saved.own.hz){saved.own.phase=0;++saved.own.now_ps;}
    }
    CHECK(__real_lq_tcg_clock_translate(&saved,original,&expected)==0);
    CHECK(lq_tcg_clock_restore(cpu,&saved,false)==0);
    CHECK(lq_tcg_clock_capture(cpu,&actual)==0);same_clock(&actual,original);
    CHECK(lq_tcg_clock_restore(cpu,&saved,true)==0);
    CHECK(lq_tcg_clock_capture(cpu,&actual)==0);same_clock(&actual,&expected);
    alias=saved;CHECK(lq_tcg_clock_translate(&alias,original,&alias)==0);same_clock(&alias,&expected);
    alias=*original;CHECK(lq_tcg_clock_translate(&saved,&alias,&alias)==0);same_clock(&alias,&expected);
    CHECK(lq_tcg_clock_restore(cpu,original,true)==0);
    CHECK(lq_tcg_clock_capture(cpu,&actual)==0);same_clock(&actual,original);
    if(phase==1) CHECK(lq_tcg_clock_restore(cpu,&first,true)==-EXDEV);
    if(phase>=2) {
        CHECK(__real_lq_tcg_clock_translate(&first,original,&expected)==0);
        CHECK(lq_tcg_clock_restore(cpu,&first,true)==0);
        CHECK(lq_tcg_clock_capture(cpu,&actual)==0);same_clock(&actual,&expected);
        printf("TCG clock restore past: phase=%u saved=",phase);print_wire(&first);
        printf(" current=");print_wire(original);printf(" result=");print_wire(&actual);puts("");fflush(stdout);
        CHECK(lq_tcg_clock_restore(cpu,original,true)==0);
        CHECK(lq_tcg_clock_capture(cpu,&actual)==0);same_clock(&actual,original);
        CHECK(__real_lq_tcg_clock_translate(&saved,original,&expected)==0);
    }
    CHECK(raw==(uint64_t)icount_get_raw() && now==qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    CHECK(budget==cpu->icount_budget && extra==cpu->icount_extra && low==cpu->neg.icount_decr.u16.low);
    CHECK(pc==ARM_CPU(cpu)->env.regs[15] && halted==cpu->halted);
    printf("TCG clock restore row: phase=%u expected=",phase);print_wire(&expected);printf(" original=");print_wire(original);puts("");fflush(stdout);
    if(phase==3){puts("TCG clock restore: phases=4 validate_only=1 global_unchanged=1 raw_unchanged=1");fflush(stdout);}
}
