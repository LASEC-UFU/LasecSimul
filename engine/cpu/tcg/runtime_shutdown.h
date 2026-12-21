/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_RUNTIME_SHUTDOWN_H
#define LQEMU_TCG_RUNTIME_SHUTDOWN_H
#include <stddef.h>
#include <stdbool.h>
typedef struct LqTcgRuntimeShutdown {
    bool callbacks_joined;
    size_t code_bytes, context_bytes;
} LqTcgRuntimeShutdown;
/* Terminal, process-wide operation for the private single-owner runtime.
 * BQL held; negotiated I/O cleanup and owner return complete; CPU, private
 * graph, mappings and external producers/readers already retired by caller.
 * Does not release every QEMU/GLib root, authorize unload or permit restart.
 * Rejected preflight leaves output unchanged. An allocation-release failure
 * returns -EIO with partial progress, which a repeated call can resume. */
int lq_tcg_runtime_shutdown(LqTcgRuntimeShutdown *);
/* Internal graph lifetime accounting, including fresh/failed objects. Acquire
 * under serialized construction; release exactly once at actual finalization.
 * Closing is terminal and prevents new private core construction/realization. */
void lq_tcg_runtime_graph_acquire(void);
void lq_tcg_runtime_graph_release(void);
unsigned lq_tcg_runtime_live_graphs(void);
bool lq_tcg_runtime_closing(void);
void lq_tcg_runtime_begin_closing(void);
#endif
