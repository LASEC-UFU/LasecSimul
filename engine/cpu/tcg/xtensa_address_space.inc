/* Composed after the inventory-bound native physmem.c; no private layout copy.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "target/xtensa/cpu.h"
#include "sysemu/cpus.h"
#include "xtensa_retire.h"
static void xtensa_as_done(LqTcgXtensaAsReceipt *receipt)
{qatomic_store_release(&receipt->state,2);}
bool lq_tcg_xtensa_as_reclaimed(const LqTcgXtensaAsReceipt *receipt)
{return receipt && qatomic_load_acquire(&receipt->state)==2;}
unsigned lq_tcg_xtensa_as_storage_freed(void)
{return qatomic_read(&lq_cpu_as_storage_freed);}
int lq_tcg_xtensa_as_retire(CPUState *cpu,MemoryRegion *root,LqTcgXtensaAsReceipt *receipt)
{
    if(!cpu || !root || !receipt || !bql_locked())return -EINVAL;
    if(current_cpu!=cpu || !qemu_cpu_is_self(cpu))return -EPERM;
    if(!lq_tcg_xtensa_core_owned(cpu) || qatomic_read(&receipt->state) ||
       cpu->running || !cpu_work_list_empty(cpu))return -EBUSY;
    if(cpu->num_ases!=1 || cpu->cpu_ases_count!=1 || !cpu->cpu_ases || !cpu->as)return -ENOTSUP;
    CPUAddressSpace *slot=&cpu->cpu_ases[0];
    CPUXtensaState *env=&XTENSA_CPU(cpu)->env;
    if(slot->cpu!=cpu || slot->as!=cpu->as || slot->as->root!=root ||
       slot->tcg_as_listener.address_space!=slot->as || !env->address_space_er ||
       QTAILQ_FIRST(&slot->as->listeners)!=&slot->tcg_as_listener ||
       QTAILQ_NEXT(&slot->tcg_as_listener,link_as) ||
       env->address_space_er->root!=env->system_er ||
       !QTAILQ_EMPTY(&env->address_space_er->listeners))return -ENOTSUP;
    if(qatomic_read(&slot->as->bounce_buffer_size) || !QLIST_EMPTY(&slot->as->map_client_list) ||
       qatomic_read(&env->address_space_er->bounce_buffer_size) ||
       !QLIST_EMPTY(&env->address_space_er->map_client_list))return -EBUSY;
    qatomic_set(&receipt->state,1);
    memory_listener_unregister(&slot->tcg_as_listener);
    /* unregister queues tcg_commit_cpu with this slot as its opaque. */
    process_queued_cpu_work(cpu);
    g_assert(cpu_work_list_empty(cpu) && !slot->tcg_as_listener.address_space);
    /* Native address_space_destroy does not invalidate cached FlatViews by
     * itself in this revision. Disable retired roots so the topology cache
     * cannot keep an ER view (and its CPU owner) alive indefinitely. */
    memory_region_set_enabled(root,false);
    memory_region_set_enabled(env->system_er,false);
    lq_cpu_as_count_retirement=true;
    cpu_address_space_destroy(cpu,0);
    address_space_destroy(env->address_space_er);
    lq_cpu_address_space_free_after_retire(env->address_space_er);
    lq_cpu_as_count_retirement=false;
    env->address_space_er=NULL;
    call_rcu(receipt,xtensa_as_done,rcu);
    return 0;
}
