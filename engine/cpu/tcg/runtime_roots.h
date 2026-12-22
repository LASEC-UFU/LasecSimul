/* Resumable terminal roots of the private ARM bootstrap and injected realization failures.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_RUNTIME_ROOTS_H
#define LQEMU_RUNTIME_ROOTS_H
#include "runtime_spaces.h"
#include "runtime_qom.h"
#include "runtime_qom_instances.h"
#include "runtime_qom_types.h"
struct LqTcgArmRuntime;
typedef struct LqTcgRuntimeRoots {
    LqTcgGlobalSpaces spaces;
    LqTcgQomRoots qom;
    LqTcgQomInstances instances;
    LqTcgQomTypes types;
    unsigned regions,machine,reset,unassigned,shutdown_posts;
    bool shutdown_complete,io_joined;
} LqTcgRuntimeRoots;
/* BQL/original owner; prepare retires all views BEFORE IO stops RCU/TCG.
 * Finish follows actual IO shutdown and join. Retry retains phase progress. */
int lq_tcg_runtime_roots_prepare(LqTcgRuntimeRoots *);
int lq_tcg_runtime_roots_finish(LqTcgRuntimeRoots *);
/* Private BQL/original-owner diagnostic; no ownership transfer. */
int lq_tcg_arm_runtime_roots_progress(struct LqTcgArmRuntime *,LqTcgRuntimeRoots *);
#endif
