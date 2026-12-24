/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_XTENSA_RUN_H
#define LQEMU_TCG_XTENSA_RUN_H
#include "host_io.h"
#include "exit_gate.h"

typedef struct LqTcgXtensaRunner {
    LqTcgHostIo *io;
    int exit_requested;
    LqTcgExitGate exit_gate;
} LqTcgXtensaRunner;

typedef struct LqTcgXtensaRunResult {
    LqRunResult result;
    LqTcgPreparedResult native;
    bool has_stop;
} LqTcgXtensaRunResult;

/* Fresh unpublished storage, live esp32 (LX6) or esp32s3 (LX7) owner under
 * BQL, between slices. The caller owns CPU/IO/backing and closes, drains and
 * detaches exit_gate before releasing them. Other native producers need
 * separate retirement. This does not create a CPU or a checked provider.
 */
int lq_tcg_xtensa_runner_init(LqTcgXtensaRunner *, LqTcgHostIo *);
bool lq_tcg_xtensa_runner_request_exit(LqTcgXtensaRunner *);
/* Owner/BQL between slices. line indexes the native extint[] inputs, not an
 * ESP peripheral interrupt-matrix source. The SoC routes those separately.
 * Invalid context/line is refused before changing IRQ state. */
int lq_tcg_xtensa_runner_set_irq(LqTcgXtensaRunner *,unsigned line,bool level);

/* Owner outside BQL, inside the native icount prepare/process pair. The
 * existing timer allowance bounds limit. Slots follow native icount, not
 * physical Xtensa cycles. Unknown exceptions (including atomic fallback)
 * return 1 with has_stop=false; caller must resolve them before publishing.
 * WAITI and RUNSTALL can both produce SLEEP; this API never clears either.
 * Negative status leaves result unchanged. No clock join, multicore policy,
 * timer dispatch, firmware loading, reset or public backend registration.
 */
int lq_tcg_xtensa_run_prepared(LqTcgXtensaRunner *, uint64_t,
                             int (*)(CPUState *), LqTcgXtensaRunResult *);
#endif
