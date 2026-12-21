/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "hw/core/cpu.h"
#include "lqemu/rcu-lifecycle.h"
#include "lqemu/tcg-lifecycle.h"
#include "lqemu/stop-protocol.h"
#include "runtime_shutdown.h"

int lq_tcg_runtime_shutdown(LqTcgRuntimeShutdown *output)
{
    static LqTcgRuntimeShutdown progress;
    const char *rcu = getenv("LASECSIMUL_LQEMU_RCU_STOP");
    if (!output) return -EINVAL;
    if (!bql_locked() || first_cpu || current_cpu ||
        !lqemu_inproc_vcpu_exited() ||
        !lqemu_inproc_io_cleanup_synchronized()) return -EBUSY;
    if (!rcu || strcmp(rcu, "1") || !lqemu_tcg_release_requested() ||
        !lqemu_tcg_context_release_requested()) return -ENOTSUP;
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
