/* AddressSpace retirement already owns its embedded RCU head. Queue storage
 * disposal separately, after that retirement callback, without reusing it.
 * SPDX-License-Identifier: GPL-3.0-or-later */
typedef struct LqCpuAddressSpaceFree {
    struct rcu_head rcu;
    AddressSpace *space;
} LqCpuAddressSpaceFree;

static void lq_cpu_address_space_free(LqCpuAddressSpaceFree *pending)
{
    g_free(pending->space);
    g_free(pending);
}

static void lq_cpu_address_space_free_after_retire(AddressSpace *space)
{
    LqCpuAddressSpaceFree *pending = g_new0(LqCpuAddressSpaceFree, 1);
    pending->space = space;
    call_rcu(pending, lq_cpu_address_space_free, rcu);
}
