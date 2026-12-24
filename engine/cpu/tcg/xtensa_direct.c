/* Direct TCG CPU owner for an explicit bounded embedding.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "qemu/guest-random.h"
#include "qemu/notify.h"
#include "sysemu/cpus.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/replay.h"
#include "sysemu/tcg.h"
#include "tcg/startup.h"
#include "accel/tcg/tcg-accel-ops.h"
#include "accel/tcg/tcg-accel-ops-icount.h"
#include "xtensa_direct.h"
#include "xtensa_retire.h"

#ifndef LQEMU_XTENSA_DIRECT_EXPERIMENT
#error Direct owner requires its explicit native composition
#endif

static struct {
    CPUState *cpus[2],*active;
    Notifier force_rcu;
    unsigned thread,count,stopping,retired;
    bool enabled,busy,notifier;
} direct;

static bool belongs(CPUState *cpu)
{
    for(unsigned i=0;i<direct.count;++i)if(direct.cpus[i]==cpu)return true;
    return false;
}
static void force_rcu(Notifier *notifier,void *opaque)
{
    CPUState *cpu=qatomic_load_acquire(&direct.active);
    if(cpu)cpu_exit(cpu);
}
int lq_tcg_xtensa_direct_enable(void)
{
    if(bql_locked() || current_cpu || first_cpu)return -EBUSY;
    if(direct.enabled)return -EALREADY;
    direct.thread=qemu_get_thread_id();direct.enabled=true;return 0;
}
int lq_tcg_xtensa_direct_create_cpu(CPUState *cpu)
{
    if(!direct.enabled || direct.thread!=qemu_get_thread_id())return -EPERM;
    if(!cpu || !bql_locked() || current_cpu || !tcg_enabled() ||
       icount_enabled()!=ICOUNT_PRECISE || replay_mode!=REPLAY_MODE_NONE)return -EINVAL;
    if(direct.stopping || direct.count==2 || belongs(cpu) ||
       !lq_tcg_xtensa_core_owned(cpu) || cpu->created || cpu->running || !cpu->stopped)return -EBUSY;
    if(!direct.count) {
        tcg_register_thread();
        direct.force_rcu.notify=force_rcu;rcu_add_force_rcu_notifier(&direct.force_rcu);
        direct.notifier=true;
    }
    tcg_cpu_init_cflags(cpu,false);
    qemu_thread_get_self(cpu->thread);cpu->thread_id=direct.thread;
    cpu->neg.can_do_io=true;
    qemu_guest_random_seed_thread_part2(cpu->random_seed);
    direct.cpus[direct.count++]=cpu;cpu_thread_signal_created(cpu);return 0;
}
static int enter(CPUState *cpu,bool allow_work)
{
    if(!direct.enabled || direct.thread!=qemu_get_thread_id())return -EPERM;
    if(!cpu || bql_locked())return -EINVAL;
    if(current_cpu || direct.busy || direct.stopping || !belongs(cpu) ||
       !cpu->created || cpu->running || (!allow_work && !cpu_work_list_empty(cpu)))return -EBUSY;
    direct.busy=true;current_cpu=cpu;qatomic_store_release(&direct.active,cpu);return 0;
}
static void leave(void)
{
    g_assert(!bql_locked() && current_cpu && !current_cpu->running);
    qatomic_store_release(&direct.active,NULL);current_cpu=NULL;direct.busy=false;
    if(direct.stopping)qatomic_store_release(&direct.retired,1);
}
int lq_tcg_xtensa_direct_call(CPUState *cpu,LqTcgXtensaDirectCall call,void *opaque)
{
    if(!call)return -EINVAL;
    int status=enter(cpu,true);if(status)return status;
    bql_lock();qemu_wait_io_event_common(cpu);
    status=call(cpu,opaque);g_assert(bql_locked());qemu_wait_io_event_common(cpu);
    bql_unlock();leave();return status;
}
int lq_tcg_xtensa_direct_inspect(CPUState *cpu,LqTcgXtensaDirectCall call,void *opaque)
{
    if(!call)return -EINVAL;
    int status=enter(cpu,false);if(status)return status;
    bql_lock();status=call(cpu,opaque);g_assert(bql_locked());bql_unlock();leave();return status;
}
int lq_tcg_xtensa_direct_run(LqTcgXtensaRunner *runner,uint64_t limit,LqTcgXtensaRunResult *out)
{
    /* Reject foreign callers before inspecting owner-only runner/IO state,
     * which can be changing during quiescence on the owner. */
    if(!direct.enabled || direct.thread!=qemu_get_thread_id())return -EPERM;
    if(!runner || !runner->io || !out)return -EINVAL;
    CPUState *cpu=runner->io->cpu;
    int status=enter(cpu,false);if(status)return status;
    if(cpu->stopped || runner->io->active || !lq_tcg_exit_gate_is_open(&runner->exit_gate)) {
        leave();return -EBUSY;
    }
    icount_prepare_for_run(cpu,INT64_MAX);
    status=lq_tcg_xtensa_run_prepared(runner,limit,tcg_cpu_exec,out);
    icount_process_data(cpu);leave();return status;
}
bool lq_tcg_xtensa_owner_stopping(void)
{return qatomic_load_acquire(&direct.stopping)!=0;}
bool lq_tcg_xtensa_owner_retired(void)
{return qatomic_load_acquire(&direct.retired)!=0;}
/* Direct mode never owns a joinable RR thread. */
bool lq_tcg_xtensa_owner_joined(void){return false;}
int lq_tcg_xtensa_owner_join(void){return -ENOTSUP;}
int lq_tcg_xtensa_owner_request_stop(void)
{
    if(!direct.enabled || direct.thread!=qemu_get_thread_id() || !bql_locked() ||
       !current_cpu || !direct.busy)return -EPERM;
    if(direct.stopping)return 0;
    if(!lq_tcg_xtensa_core_all_quiesced())return -EBUSY;
    qatomic_store_release(&direct.stopping,1);
    for(unsigned i=0;i<direct.count;++i) {
        CPUState *cpu=direct.cpus[i];
        g_assert(!cpu->running && !cpu->as && cpu_work_list_empty(cpu));
        cpu->stop=false;cpu->stopped=true;tcg_cpu_destroy(cpu);
        direct.cpus[i]=NULL;
    }
    if(direct.notifier) {
        rcu_remove_force_rcu_notifier(&direct.force_rcu);direct.notifier=false;
    }
    /* The fence is published only by leave(), after callback/TLS return. */
    return 0;
}
