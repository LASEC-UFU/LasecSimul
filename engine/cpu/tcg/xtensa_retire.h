/* Opt-in native Xtensa graph retirement. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_XTENSA_RETIRE_H
#define LQEMU_TCG_XTENSA_RETIRE_H
#include "qemu/typedefs.h"
#include "qemu/rcu.h"
#include <stdbool.h>
typedef struct LqTcgXtensaAsReceipt {
    struct rcu_head rcu;
    unsigned state;
} LqTcgXtensaAsReceipt;
/* Native-physmem composition, private slots kept until final listener commit.
 * Owner/BQL, quiesced CPU, all users/producers excluded. ER is retired too.
 * Receipt/CPU/roots outlive completion and any nested FlatView callbacks. */
int lq_tcg_xtensa_as_retire(CPUState *,MemoryRegion *,LqTcgXtensaAsReceipt *);
bool lq_tcg_xtensa_as_reclaimed(const LqTcgXtensaAsReceipt *);
unsigned lq_tcg_xtensa_as_storage_freed(void);
bool lq_tcg_xtensa_core_owned(CPUState *);
bool lq_tcg_xtensa_core_all_quiesced(void);
/* Native RR composition. Request on shared owner/BQL only after ALL owned
 * CPUs are quiesced and AS-retired. Join on host outside BQL, serialized.
 * Terminal: no new owner/context or runtime restart is admitted afterwards. */
bool lq_tcg_xtensa_owner_stopping(void);
int lq_tcg_xtensa_owner_request_stop(void);
int lq_tcg_xtensa_owner_join(void);
bool lq_tcg_xtensa_owner_joined(void);
/* Retirement fence: RR requires its actual join; a direct owner requires
 * all CPU callbacks returned, producer notifier removed and TLS cleared.
 * Neither fence implies native-runtime restart or module unload. */
bool lq_tcg_xtensa_owner_retired(void);
int lq_tcg_xtensa_retired_tb_flush(CPUState *);
int lq_tcg_xtensa_retired_trace_free(CPUState *);
#endif
