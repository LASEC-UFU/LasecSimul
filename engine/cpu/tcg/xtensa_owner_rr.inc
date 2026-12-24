/* Composed after the native RR source with explicit terminal-loop hooks.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "xtensa_retire.h"
static unsigned xtensa_stop_requested,xtensa_thread_exited,xtensa_thread_joined;
static QemuThread *xtensa_join_thread;
bool lq_tcg_xtensa_owner_stopping(void)
{return qatomic_load_acquire(&xtensa_stop_requested)!=0;}
bool lq_tcg_xtensa_owner_joined(void)
{return qatomic_load_acquire(&xtensa_thread_joined)!=0;}
bool lq_tcg_xtensa_owner_retired(void)
{return lq_tcg_xtensa_owner_joined();}
int lq_tcg_xtensa_owner_request_stop(void)
{
    if(!bql_locked() || !current_cpu || !qemu_cpu_is_self(current_cpu))return -EPERM;
    if(!lq_tcg_xtensa_core_all_quiesced())return -EBUSY;
    if(lq_tcg_xtensa_owner_stopping())return 0;
    xtensa_join_thread=first_cpu->thread;
    qatomic_store_release(&xtensa_stop_requested,1);
    CPUState *cpu;CPU_FOREACH(cpu){cpu->stop=true;cpu_exit(cpu);}
    return 0;
}
/* Called on the RR owner under BQL after its last process_data. */
static void xtensa_rr_finish(Notifier *force_rcu)
{
    g_assert(lq_tcg_xtensa_owner_stopping() && lq_tcg_xtensa_core_all_quiesced());
    rr_stop_kick_timer();
    if(rr_kick_vcpu_timer){timer_free(rr_kick_vcpu_timer);rr_kick_vcpu_timer=NULL;}
    qatomic_set(&rr_current_cpu,NULL);
    CPUState *cpu;CPU_FOREACH(cpu) {
        g_assert(!cpu->running && cpu_work_list_empty(cpu) && !cpu->as);
        cpu->stop=false;cpu->stopped=true;tcg_cpu_destroy(cpu);
    }
    current_cpu=NULL;bql_unlock();
    rcu_remove_force_rcu_notifier(force_rcu);rcu_unregister_thread();
    qatomic_store_release(&xtensa_thread_exited,1);
}
int lq_tcg_xtensa_owner_join(void)
{
    if(bql_locked() || current_cpu)return -EPERM;
    if(lq_tcg_xtensa_owner_joined())return 0;
    if(!lq_tcg_xtensa_owner_stopping() || !xtensa_join_thread)return -EBUSY;
    qemu_thread_join(xtensa_join_thread);
    g_assert(qatomic_load_acquire(&xtensa_thread_exited));
    qatomic_store_release(&xtensa_thread_joined,1);return 0;
}
