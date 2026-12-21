/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_PTIMER_SNAPSHOT_H
#define LQEMU_TCG_PTIMER_SNAPSHOT_H
#include "ptimer_core.h"
#define LQ_TCG_PTIMER_SNAPSHOT_VERSION 1u
#define LQ_TCG_PTIMER_WIRE_SIZE 112u
/* Owned numeric component record, not a wire ABI or entire queue snapshot.
 * Mapping witnesses retain fractional-ns phase. No native pointers/layouts. */
typedef struct LqTcgPtimerSnapshot {
    uint32_t version, policy, enabled, priority;
    uint64_t limit, delta;
    uint32_t period_frac;
    int64_t period, last_event, next_event;
    int64_t native_now_ns, core_now_ps, probe_ps, probe_next_ps, event_ps;
    uint64_t event_sequence; /* diagnostic; never restores an old queue ticket */
} LqTcgPtimerSnapshot;
/* Owner/BQL, no queue dispatch/transaction, no concurrent writers. Output must
 * be separate caller storage. Pure affine host callbacks. Refusals preserve
 * output and timer/route/queue. Legacy bound VMState remains unsupported. */
int lq_tcg_ptimer_core_capture(LqTcgPtimerCore *, LqTcgPtimerSnapshot *);
/* Restore the logical timer domain into the SAME current queue; queue time
 * never rewinds. Host/opaque must outlive binding. Mapping must reproduce the
 * saved witness/pending offsets relative to current queue time and native now.
 * Existing ties retain order; this source gets a fresh sequence. Whole-queue
 * ordering restoration is separate. Validate-only is nonmutating. Apply
 * schedules/cancels before native-field publication, then notifies changed.
 * This component is not aggregate CPU/controller/clock snapshot application. */
int lq_tcg_ptimer_core_restore(LqTcgPtimerCore *, const LqTcgPtimerSnapshot *,
                               const LqTcgPtimerHost *, bool apply);
/* Composition bridges under BQL. Borrowed binding, never retain past unbind.
 * Reading logical time also requires the binding owner and uses its existing
 * monotonic/fail-stop clock path. No independent clock origin is introduced. */
LqTcgPtimerCore *lq_tcg_ptimer_core_find(ptimer_state *);
int64_t lq_tcg_ptimer_core_now(ptimer_state *);
/* Fixed big-endian numeric record; reserved bytes must be zero. Decode owns
 * its output and preserves it on refusal. This checks representation only;
 * interval, live ownership and mapping validation still precede application. */
int lq_tcg_ptimer_encode(const LqTcgPtimerSnapshot *, void *, size_t);
int lq_tcg_ptimer_decode(const void *, size_t, LqTcgPtimerSnapshot *);
#endif
