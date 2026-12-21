/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "hw/core/cpu.h"
#include "lqemu/rcu-lifecycle.h"
#include "lqemu/tcg-lifecycle.h"
#include "lqemu/stop-protocol.h"
#include "runtime_shutdown.h"
static unsigned live_graphs;
static bool closing;
void lq_tcg_runtime_graph_acquire(void)
{
    g_assert(!qatomic_load_acquire(&closing));qatomic_inc(&live_graphs);
}
void lq_tcg_runtime_graph_release(void)
{
    g_assert(qatomic_fetch_dec(&live_graphs)>0);
}
unsigned lq_tcg_runtime_live_graphs(void){return qatomic_load_acquire(&live_graphs);}
bool lq_tcg_runtime_closing(void){return qatomic_load_acquire(&closing);}
void lq_tcg_runtime_begin_closing(void){qatomic_store_release(&closing,true);}

int lq_tcg_runtime_shutdown(LqTcgRuntimeShutdown *output)
{
    static LqTcgRuntimeShutdown progress;
    const char *rcu = getenv("LASECSIMUL_LQEMU_RCU_STOP");
    if (!output) return -EINVAL;
    if (!bql_locked() || first_cpu || current_cpu || lq_tcg_runtime_live_graphs() ||
        !lqemu_inproc_vcpu_exited() ||
        !lqemu_inproc_io_cleanup_synchronized()) return -EBUSY;
    if (!rcu || strcmp(rcu, "1") || !lqemu_tcg_release_requested() ||
        !lqemu_tcg_context_release_requested()) return -ENOTSUP;
    lq_tcg_runtime_begin_closing();
    if (!progress.callbacks_joined) {
        int stopped = lqemu_rcu_stop_callbacks_prepared(lqemu_tcg_prepare_release);
        if (stopped != 1) return stopped < 0 ? -EBUSY : -ENOTSUP;
        progress.callbacks_joined = true;
    }
    if (!progress.code_bytes) progress.code_bytes = lqemu_tcg_release_code();
    if (progress.code_bytes && !progress.context_bytes)
        progress.context_bytes = lqemu_tcg_release_contexts();
    *output = progress;
    return progress.code_bytes && progress.context_bytes ? 0 : -EIO;
}
