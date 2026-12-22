/* Whole-QOM instance membership and terminal admission closure.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_RUNTIME_QOM_INSTANCES_H
#define LQEMU_RUNTIME_QOM_INSTANCES_H
#include <stdbool.h>
#include <stdint.h>
typedef struct LqTcgQomInstances {
    uint64_t created,disposed,operations;
    unsigned live,retiring;
    bool closed;
} LqTcgQomInstances;
/* BQL-held snapshots, identities are borrowed and never dereferenced by
 * diagnostics. Visitors must not infer ownership from the address. */
int lq_tcg_qom_instances_stats(LqTcgQomInstances *);
int lq_tcg_qom_instances_visit(void (*)(const char *,const void *,void *),void *);
/* Original runtime owner/BQL after QOM tree closure. Refusal preserves output.
 * Success requires all tracked lifetimes AND in-flight operations complete,
 * releases registry storage/lock and permanently rejects new Object activity.
 * Does not release type tables or authorize module unload/restart. */
int lq_tcg_seal_qom_instances(LqTcgQomInstances *);
#endif
