/* Native graph retirement, included in xtensa_core.c only with the explicit
 * lifecycle composition. SPDX-License-Identifier: GPL-3.0-or-later */
#include "xtensa_run.h"
#include "exec/breakpoint.h"
#include "exec/gdbstub.h"
#include "hw/irq.h"
#include "qemu/timer.h"
#include "sysemu/cpus.h"
#include "gdbstub/internals.h"
enum { XT_QUIESCED=3,XT_AS_RETIRED,XT_CPU_RETIRED,XT_CPU_RELEASED };
bool lq_tcg_xtensa_core_owned(CPUState *cpu)
{
    for(unsigned i=0;i<2;++i)if(runtime.slots[i] && runtime.slots[i]->cpu && CPU(runtime.slots[i]->cpu)==cpu)return true;
    return false;
}
bool lq_tcg_xtensa_core_all_quiesced(void)
{
    if(!bql_locked())return false;
    unsigned expected=0,count=0;
    for(unsigned i=0;i<2;++i)if(runtime.slots[i]) {
        if(runtime.slots[i]->state!=XT_AS_RETIRED)return false;
        ++expected;
    }
    CPUState *cpu;CPU_FOREACH(cpu) {
        if(!lq_tcg_xtensa_core_owned(cpu) || cpu->running || cpu->as || cpu->cpu_ases ||
           cpu->cpu_ases_count || !cpu_work_list_empty(cpu))return false;
        ++count;
    }
    return expected && count==expected;
}
int lq_tcg_xtensa_core_quiesce(LqTcgXtensaCore *core,LqTcgXtensaRunner *runner)
{
    if(!core || !runner || !bql_locked())return -EINVAL;
    if(!core->cpu)return -EBUSY;
    CPUState *cpu=CPU(core->cpu);CPUXtensaState *env=&core->cpu->env;
    if(current_cpu!=cpu || !qemu_cpu_is_self(cpu))return -EPERM;
    if(core->state>=XT_QUIESCED)return core->retired_runner==runner?0:-EINVAL;
    if(core->state!=2)return -EBUSY;
    if(!runner->io || runner->io->cpu!=cpu || runner->io->active || cpu->running ||
       !cpu_work_list_empty(cpu) || runner->exit_gate.cpu!=cpu)return -EBUSY;
    /* External GDB transport has its own target/process aliases and must be
     * retired by a separate protocol. Direct checked break/step is allowed. */
    if(gdbserver_state.init || gdbserver_state.c_cpu || gdbserver_state.g_cpu ||
       gdbserver_state.query_cpu)return -ENOTSUP;
    if(!lq_tcg_exit_gate_detach(&runner->exit_gate))return -EBUSY;
    cpu->watchpoint_hit=NULL;
    memset(env->cpu_breakpoint,0,sizeof(env->cpu_breakpoint));
    memset(env->cpu_watchpoint,0,sizeof(env->cpu_watchpoint));
    CPUBreakpoint *bp;CPUWatchpoint *wp;
    while((bp=QTAILQ_FIRST(&cpu->breakpoints)))cpu_breakpoint_remove_by_ref(cpu,bp);
    while((wp=QTAILQ_FIRST(&cpu->watchpoints)))cpu_watchpoint_remove_by_ref(cpu,wp);
    cpu_single_step(cpu,0);
    clock_clear_callback(core->cpu->clock);
    for(unsigned i=0;i<env->config->nccompare;++i) {
        if(env->ccompare[i].timer)timer_free(env->ccompare[i].timer);
        env->ccompare[i].timer=NULL;
    }
    env->sregs[INTENABLE]=env->sregs[INTSET]=0;env->pending_irq_level=0;
    cpu_reset_interrupt(cpu,CPU_INTERRUPT_HARD);
    env->runstall=true;cpu->halted=true;cpu->stop=true;cpu_exit(cpu);
    runner->io->cpu=NULL;core->retired_runner=runner;core->state=XT_QUIESCED;return 0;
}
int lq_tcg_xtensa_core_retire_as(LqTcgXtensaCore *core)
{
    if(!core || !bql_locked())return -EINVAL;
    if(!core->cpu || current_cpu!=CPU(core->cpu) || !qemu_cpu_is_self(CPU(core->cpu)))return -EPERM;
    if(core->state==XT_AS_RETIRED)return 0;
    if(core->state!=XT_QUIESCED)return -EBUSY;
    int status=lq_tcg_xtensa_as_retire(CPU(core->cpu),&core->memory,&core->as_receipt);
    if(!status)core->state=XT_AS_RETIRED;
    return status;
}
bool lq_tcg_xtensa_core_as_reclaimed(const LqTcgXtensaCore *core)
{return core && lq_tcg_xtensa_as_reclaimed(&core->as_receipt);}
static void xtensa_cpu_done(LqTcgXtensaCpuReceipt *receipt)
{qatomic_store_release(&receipt->complete,1);}
bool lq_tcg_xtensa_core_cpu_reclaimed(const LqTcgXtensaCore *core)
{return core && qatomic_load_acquire(&core->cpu_receipt.complete);}
int lq_tcg_xtensa_core_retire_cpu(LqTcgXtensaCore *core)
{
    if(!core || !bql_locked())return -EINVAL;
    if(current_cpu || !lq_tcg_xtensa_owner_retired())return -EBUSY;
    if(core->state==XT_CPU_RETIRED || core->state==XT_CPU_RELEASED)return 0;
    if(core->state!=XT_AS_RETIRED || !lq_tcg_xtensa_core_as_reclaimed(core))return -EBUSY;
    CPUState *cpu=CPU(core->cpu);
    if(cpu->running || !cpu->stopped || cpu->created || !cpu_work_list_empty(cpu) ||
       cpu->as || cpu->cpu_ases || cpu->cpu_ases_count || core->cpu->env.address_space_er)return -EBUSY;
    if(!qdev_is_realized(DEVICE(cpu)) || !QTAILQ_EMPTY(&cpu->breakpoints) ||
       !QTAILQ_EMPTY(&cpu->watchpoints) || cpu->watchpoint_hit || gdbserver_state.init)return -ENOTSUP;
    int status=lq_tcg_xtensa_retired_tb_flush(cpu);if(status)return status;
    status=lq_tcg_xtensa_retired_trace_free(cpu);if(status)return status;
    g_assert(cpu->tb_jmp_cache);
    qdev_unrealize(DEVICE(cpu));g_assert(!qdev_is_realized(DEVICE(cpu)));
    /* This native revision queues jump-cache reclamation but keeps the old
     * pointer, just as tlb_destroy keeps its freed table addresses. */
    cpu->tb_jmp_cache=NULL;
    for(unsigned i=0;i<NB_MMU_MODES;++i) {
        cpu->neg.tlb.f[i].table=NULL;cpu->neg.tlb.f[i].mask=0;cpu->neg.tlb.d[i].fulltlb=NULL;
    }
    if(cpu->gdb_regs)gdb_unregister_coprocessor_all(cpu);
    core->state=XT_CPU_RETIRED;call_rcu(&core->cpu_receipt,xtensa_cpu_done,rcu);return 0;
}
int lq_tcg_xtensa_core_release_cpu(LqTcgXtensaCore *core)
{
    if(!core || !bql_locked())return -EINVAL;
    if(core->state==XT_CPU_RELEASED)return 0;
    if(current_cpu || !lq_tcg_xtensa_owner_retired() || core->state!=XT_CPU_RETIRED ||
       !lq_tcg_xtensa_core_cpu_reclaimed(core))return -EBUSY;
    CPUState *cpu=CPU(core->cpu);CPUXtensaState *env=&core->cpu->env;
    if(qatomic_read(&OBJECT(cpu)->ref)!=1 || cpu->created || cpu->running || !cpu->stopped ||
       qdev_is_realized(DEVICE(cpu)) || cpu->as || cpu->cpu_ases || cpu->cpu_ases_count ||
       !cpu_work_list_empty(cpu) || cpu->gdb_regs || env->address_space_er ||
       !env->system_er || env->system_er->container || !QTAILQ_EMPTY(&env->system_er->subregions) ||
       qatomic_read(&OBJECT(env->system_er)->ref)!=1)return -EBUSY;
    /* RR shares these allocations. Split the first released CPU from any
     * remaining graph, after the shared thread's actual join. */
    for(unsigned i=0;i<2;++i)if(runtime.slots[i] && runtime.slots[i]->cpu && runtime.slots[i]!=core) {
        CPUState *peer=CPU(runtime.slots[i]->cpu);
        if(peer->thread==cpu->thread || peer->halt_cond==cpu->halt_cond) {
            if(peer->thread!=cpu->thread || peer->halt_cond!=cpu->halt_cond)return -ENOTSUP;
            cpu->thread=g_new0(QemuThread,1);cpu->halt_cond=g_new0(QemuCond,1);qemu_cond_init(cpu->halt_cond);
        }
    }
    MemoryRegion *er=env->system_er;env->system_er=NULL;
    object_unparent(OBJECT(er));g_free(er);
    qemu_free_irqs(env->irq_inputs,env->config->ninterrupt);env->irq_inputs=NULL;
    memset(env->ext_irq_inputs,0,sizeof(env->ext_irq_inputs));
    qemu_free_irq(env->runstall_irq);env->runstall_irq=NULL;
    if(env->ext){qemu_vfree(env->ext);env->ext=NULL;}
    object_property_set_link(OBJECT(cpu),"memory",NULL,&error_abort);
    core->cpu=NULL;core->state=XT_CPU_RELEASED;object_unparent(OBJECT(cpu));return 0;
}
int lq_tcg_xtensa_core_dispose(LqTcgXtensaCore **slot)
{
    if(!slot || !bql_locked())return -EINVAL;
    LqTcgXtensaCore *core=*slot;if(!core)return 0;
    if((uintptr_t)slot>=(uintptr_t)core && (uintptr_t)slot-(uintptr_t)core<sizeof(*core))return -EINVAL;
    if(current_cpu || !lq_tcg_xtensa_owner_retired() || core->state!=XT_CPU_RELEASED || core->cpu ||
       core->memory.container || !QTAILQ_EMPTY(&core->memory.subregions) ||
       qatomic_read(&OBJECT(core)->ref)!=(OBJECT(core)->parent?2:1) ||
       qatomic_read(&OBJECT(&core->memory)->ref)!=1 || qatomic_read(&OBJECT(core->clock)->ref)!=1 ||
       core->clock->callback)return -EBUSY;
    for(unsigned i=0;i<2;++i)if(runtime.slots[i]==core)runtime.slots[i]=NULL;
    object_unparent(OBJECT(core));*slot=NULL;object_unref(OBJECT(core));return 0;
}
