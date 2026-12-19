/* AddressSpace retirement already owns its embedded RCU head. Queue storage
 * disposal separately, after that retirement callback, without reusing it.
 * SPDX-License-Identifier: GPL-3.0-or-later */
typedef struct LqCpuAddressSpaceFree {
    struct rcu_head rcu;
    AddressSpace *space;
    bool counted;
} LqCpuAddressSpaceFree;
static bool lq_cpu_as_count_retirement;
static unsigned lq_cpu_as_storage_freed;

static void lq_cpu_address_space_free(LqCpuAddressSpaceFree *pending)
{
    g_free(pending->space);
    if (pending->counted) qatomic_inc(&lq_cpu_as_storage_freed);
    g_free(pending);
}

static void lq_cpu_address_space_free_after_retire(AddressSpace *space)
{
    LqCpuAddressSpaceFree *pending = g_new0(LqCpuAddressSpaceFree, 1);
    pending->space = space;
    pending->counted = lq_cpu_as_count_retirement;
    call_rcu(pending, lq_cpu_address_space_free, rcu);
}
