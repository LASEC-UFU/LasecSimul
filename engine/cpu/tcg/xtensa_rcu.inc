/* Appended to native RCU with renamed raw register/unregister/init functions.
 * Only this Windows private profile defers the constructor until activation.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/main-loop.h"
#include "xtensa_runtime.h"
static __thread bool xtensa_rcu_attached;
void rcu_register_thread(void)
{
    g_assert(!xtensa_rcu_attached);lq_xtensa_rcu_register_raw();xtensa_rcu_attached=true;
}
void rcu_unregister_thread(void)
{
    g_assert(xtensa_rcu_attached);lq_xtensa_rcu_unregister_raw();xtensa_rcu_attached=false;
}
int lq_tcg_xtensa_rcu_start(void)
{
    static gsize initialized;
    if(g_once_init_enter(&initialized)){lq_xtensa_rcu_initialize();g_once_init_leave(&initialized,1);}
    if(!xtensa_rcu_attached)rcu_register_thread();
    return get_ptr_rcu_reader()->depth || get_ptr_rcu_reader()->ctr?-EBUSY:0;
}
int lq_tcg_xtensa_rcu_release(void)
{
    if(!xtensa_rcu_attached || bql_locked())return -EINVAL;
    if(get_ptr_rcu_reader()->depth || get_ptr_rcu_reader()->ctr)return -EBUSY;
    rcu_unregister_thread();return 0;
}
