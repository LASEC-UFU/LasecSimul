/* Composed at the end of the inventory-bound native physmem translation unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_address_space.h"
#include "sysemu/cpus.h"
#include "arm_service.h"

static void lq_tcg_as_complete(LqTcgAsRetirement *receipt)
{
    qatomic_store_release(&receipt->state, 2);
}

bool lq_tcg_as_reclaimed(const LqTcgAsRetirement *receipt)
{
    return receipt && qatomic_load_acquire(&receipt->state) == 2;
}

int lq_tcg_as_retire(CPUState *cpu, MemoryRegion *root, LqTcgAsRetirement *receipt)
{
    if (!cpu || !root || !receipt || !bql_locked()) return -EINVAL;
    if (current_cpu != cpu || !qemu_cpu_is_self(cpu)) return -EPERM;
    if (qatomic_read(&receipt->state) || qatomic_read(&cpu->running) || !cpu_work_list_empty(cpu))
        return -EBUSY;
    if (!tcg_enabled() || ((first_cpu != cpu || CPU_NEXT(cpu)) && !lq_tcg_arm_service_as_owner(cpu)) || cpu->num_ases != 1 ||
        cpu->cpu_ases_count != 1 || !cpu->cpu_ases || !cpu->as) return -ENOTSUP;
    CPUAddressSpace *slot = &cpu->cpu_ases[0];
    if (slot->cpu != cpu || slot->as != cpu->as || slot->as->root != root ||
        slot->tcg_as_listener.address_space != slot->as ||
        slot->memory_dispatch != address_space_to_dispatch(slot->as)) return -ENOTSUP;
    receipt->spaces = 1;
    qatomic_set(&receipt->state, 1);
    memory_listener_unregister(&slot->tcg_as_listener);
    /* unregister queues a final commit borrowing this very slot. */
    process_queued_cpu_work(cpu);
    g_assert(cpu_work_list_empty(cpu));
    g_assert(!slot->tcg_as_listener.address_space && slot->as &&
             slot->memory_dispatch == address_space_to_dispatch(slot->as));
    cpu_address_space_destroy(cpu, 0);
    g_assert(!cpu->as && !cpu->cpu_ases && !cpu->cpu_ases_count);
    /* FIFO RCU order: native AS retirement, separate storage free, receipt. */
    call_rcu(receipt, lq_tcg_as_complete, rcu);
    return 0;
}
