/* Checked instance operations through the real runtime owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "exec/gdbstub.h"
static uint64_t ops_reg(unsigned reg,unsigned width)
{
    uint64_t value=0;unsigned bits=0;
    CHECK(lq_tcg_arm_instance_get_reg(instance,reg,&value,&bits)==0 && bits==width);
    return value;
}
static unsigned ops_number(CPUState *cpu,const char *name)
{
    bql_lock();GArray *list=gdb_get_register_list(cpu);unsigned reg=UINT_MAX,found=0;
    for(unsigned n=0;n<list->len;++n) {
        GDBRegDesc *d=&g_array_index(list,GDBRegDesc,n);
        if(d->name && !strcmp(d->name,name)){reg=d->gdb_reg;++found;}
    }
    g_array_unref(list);bql_unlock();CHECK(found==1);return reg;
}
static void *ops_foreign(void *opaque)
{
    uint64_t value=0x123456789;unsigned bits=777;
    CHECK(lq_tcg_arm_instance_get_reg(opaque,0,&value,&bits)==-EPERM);
    CHECK(value==0x123456789 && bits==777 && !bql_locked());return NULL;
}
static void ops_run(unsigned expected,LqStop stop)
{
    unsigned count=0;
    for(unsigned attempt=0;attempt<16;++attempt) {
        LqTcgArmRunResult answer;
        CHECK(lq_tcg_arm_instance_run(instance,32,__real_tcg_cpu_exec,&answer)==0 && answer.has_stop);
        count+=answer.result.instructions;total_guest+=answer.result.instructions;
        CHECK(count<=expected);
        if(answer.result.stop==stop){CHECK(count==expected);return;}
        CHECK(answer.result.stop==LQ_STOP_EXIT);
    }
    CHECK(false);
}
static int runtime_operations(LqTcgArmInstance *in,void *opaque)
{
    CPUState *cpu=lq_tcg_arm_core_cpu(lq_tcg_arm_instance_core(in));
    CHECK(instance==in && current_cpu==cpu && !bql_locked());
    QemuThread foreign;qemu_thread_create(&foreign,"ops-foreign",ops_foreign,in,QEMU_THREAD_JOINABLE);
    qemu_thread_join(&foreign);
    CHECK(ops_reg(0,32)==41);
    CHECK(lq_tcg_arm_instance_set_reg(in,0,0x1234)==0 && ops_reg(0,32)==0x1234);
    CHECK(lq_tcg_arm_instance_set_reg(in,0,UINT64_C(1)<<32)==-ERANGE && ops_reg(0,32)==0x1234);
    uint64_t value=123;unsigned bits=777;
    CHECK(lq_tcg_arm_instance_get_reg(in,UINT_MAX,&value,&bits)==-ENOENT && value==123 && bits==777);
    bql_lock();CHECK(lq_tcg_arm_instance_get_reg(in,0,&value,&bits)==-EINVAL);bql_unlock();
    unsigned primask=ops_number(cpu,"primask"),d0=ops_number(cpu,"d0");
    CHECK(lq_tcg_arm_instance_set_reg(in,primask,255)==0 && ops_reg(primask,32)==1);
    CHECK(lq_tcg_arm_instance_set_reg(in,primask,0)==0);
    CHECK(lq_tcg_arm_instance_set_reg(in,d0,UINT64_C(0x123456789abcdef))==0);
    CHECK(ops_reg(d0,64)==UINT64_C(0x123456789abcdef));
    uint8_t byte=0x55;unsigned reads=instance_reads,writes=instance_writes;
    CHECK(lq_tcg_arm_instance_debug_access(in,0x40000000,&byte,1,false)==-ENXIO && byte==0x55);
    CHECK(lq_tcg_arm_instance_debug_access(in,0x40000000,&byte,1,true)==-ENXIO);
    CHECK(instance_reads==reads && instance_writes==writes);
    CHECK(lq_tcg_arm_instance_debug_access(in,0x20000000,&byte,1,false)==0 && byte==0xa5);
    const uint8_t code[]={7,0x20,3,0x49,8,0x60,0,0xbf,0x30,0xbf};
    uint8_t literal[4];stl_le_p(literal,0x20000004);
    CHECK(lq_tcg_arm_instance_debug_access(in,0x300,(void *)code,sizeof(code),true)==0);
    CHECK(lq_tcg_arm_instance_debug_access(in,0x310,literal,4,true)==0);
    CHECK(lq_tcg_arm_instance_set_reg(in,15,0x301)==0);
    CHECK(lq_tcg_arm_instance_breakpoint(in,0x300,true)==0);
    CHECK(lq_tcg_arm_instance_breakpoint(in,0x300,true)==0);
    ops_run(0,LQ_STOP_BREAKPOINT);
    CHECK(lq_tcg_arm_instance_breakpoint(in,0x300,false)==0);
    CHECK(lq_tcg_arm_instance_breakpoint(in,0x300,false)==-ENOENT);
    CHECK(lq_tcg_arm_instance_watchpoint(in,0x20000004,4,LQ_ACCESS_WRITE,true)==0);
    ops_run(2,LQ_STOP_WATCHPOINT);CHECK(ldl_le_p(ram_data+4)==0);
    CHECK(lq_tcg_arm_instance_watchpoint(in,0x20000004,4,LQ_ACCESS_WRITE,false)==0);
    CHECK(lq_tcg_arm_instance_watchpoint(in,0x20000004,4,LQ_ACCESS_WRITE,false)==-ENOENT);
    CHECK(lq_tcg_arm_instance_watchpoint(in,0x20000004,4,LQ_ACCESS_EXEC,true)==-EINVAL);
    instance_run_to(1,LQ_STOP_BUDGET);CHECK(ldl_le_p(ram_data+4)==7);
    CHECK(lq_tcg_arm_instance_set_reg(in,15,0x301)==0);
    instance_run_to(2,LQ_STOP_BUDGET);CHECK(ops_reg(0,32)==7);
    CHECK(lq_tcg_arm_instance_set_reg(in,15,0x301)==0);
    flash_data[0x300]=9;
    CHECK(lq_tcg_arm_instance_invalidate(in,0x300,2)==0);
    instance_run_to(2,LQ_STOP_BUDGET);CHECK(ops_reg(0,32)==9);
    CHECK(lq_tcg_arm_instance_invalidate(in,0x40000000,4)==-ENXIO);
    instance_run_to(1,LQ_STOP_BUDGET);CHECK(ldl_le_p(ram_data+4)==9);
    instance_run_to(2,LQ_STOP_SLEEP);CHECK(total_guest==26);
    bql_lock();CHECK(lq_tcg_clock_hold_native_warp(cpu,true)==0);
    CHECK(lq_tcg_clock_publish_completed_single(cpu)==0);bql_unlock();
    uint64_t raw=icount_get_raw();size_t needed=0;
    CHECK(lq_tcg_arm_instance_save(in,NULL,0,&needed)==0 && needed>288);
    uint8_t *saved=g_malloc(needed);memset(saved,0x5a,needed);size_t required=0;
    CHECK(lq_tcg_arm_instance_save(in,saved,1,&required)==-ENOSPC && required==needed && saved[0]==0x5a);
    CHECK(lq_tcg_arm_instance_save(in,saved,needed,&required)==0 && required==needed);
    CHECK(lq_tcg_arm_instance_set_reg(in,0,0xaa)==0);ram_data[4]=0x6b;
    uint8_t *bad=g_memdup2(saved,needed);bad[0]^=1;
    CHECK(lq_tcg_arm_instance_load(in,bad,needed)==-EBADMSG && ops_reg(0,32)==0xaa);
    CHECK(lq_tcg_arm_instance_load(in,saved,needed)==0 && ops_reg(0,32)==9);
    CHECK(ram_data[4]==0x6b && (uint64_t)icount_get_raw()==raw);
    CHECK(ops_reg(d0,64)==UINT64_C(0x123456789abcdef));
    LqTcgPtimerCore route;LqEvents queue;LqEvent *storage[1];
    bql_lock();int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    CHECK(lq_events_init(&queue,storage,1,now*1000));lq_tcg_ptimer_core_init(&route);
    ARMv7MState *system=ARMV7M(OBJECT(ARM_CPU(cpu)->env.nvic)->parent);
    LqTcgPtimerHost host={&queue,NULL,route_now,route_deadline,route_failed,0};
    CHECK(lq_tcg_ptimer_core_bind(&route,system->systick[M_REG_NS].ptimer,&host)==0);bql_unlock();
    size_t bound_size=0;CHECK(lq_tcg_arm_instance_save(in,NULL,0,&bound_size)==0);
    uint8_t *bound=g_malloc(bound_size);CHECK(lq_tcg_arm_instance_save(in,bound,bound_size,&required)==0);
    CHECK(lq_tcg_arm_instance_load(in,bound,bound_size)==-ENOTSUP);
    CHECK(lq_tcg_arm_instance_set_reg(in,0,0xbb)==0);
    LqTcgPtimerHost target=host;
    CHECK(lq_tcg_arm_instance_load_core(in,bound,bound_size,&route,&target)==0 && ops_reg(0,32)==9);
    CHECK(ram_data[4]==0x6b && (uint64_t)icount_get_raw()==raw);
    bql_lock();CHECK(lq_tcg_ptimer_core_unbind(&route)==0);
    CHECK(lq_tcg_clock_hold_native_warp(cpu,false)==0);bql_unlock();
    g_free(bound);g_free(bad);g_free(saved);
    CHECK(lq_tcg_arm_instance_set_irq(in,UINT_MAX,true)==-EINVAL);
    CHECK(lq_tcg_arm_instance_set_irq(in,0,true)==0 && lq_tcg_arm_instance_set_irq(in,0,false)==0);
    CHECK(instance_reads==reads && instance_writes==writes && !native_load_calls);
    puts("ARM instance operations complete: guest=26 registers=1 memory=1 break=1 watch=1 invalidate=1 nativeRestore=1 coreRestore=1 refusals=1 rawPreserved=1 ramPreserved=1 nativeLoads=0");
    return 0;
}
