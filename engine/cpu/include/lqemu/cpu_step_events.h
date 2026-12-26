/* Optional receipt of committed instruction-atomic interrupt entry.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_STEP_EVENTS_H
#define LQEMU_CPU_STEP_EVENTS_H
#include "cpu_step.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LQ_CPU_STEP_EVENTS_API_VERSION 1u
#define LQ_CPU_STEP_NO_IRQ UINT32_MAX
typedef struct LqCpuStepEventsApi {
    uint32_t api_version,struct_size;
    int (*completed_irq)(LqCpu *,uint64_t completed_token,uint32_t *line);
} LqCpuStepEventsApi;
/* Read-only, same owner/lifetime/reentry rules as checked v2. A successful
 * positive-cycle finish publishes one receipt keyed by its plan token. It
 * contains the accepted external line, or NO_IRQ for an ordinary instruction
 * or a committed instruction phase negotiated through step API version 2.
 * begin, cancel, refused/failed finish, breakpoint and cancelled exit publish
 * nothing. The last receipt persists until another successful finish/reset.
 * Queries may repeat; the host must dispatch each committed token only once.
 * Invalid tokens/status preserve output. Reset invalidates receipts while
 * retaining the planning token's monotonicity. External level changes after
 * begin cannot change the already admitted line. No flag is cleared by this
 * query: the board applies its own acknowledgement at the accepted completion
 * edge, outside native callbacks. This does not claim physical bus phases. */
const LqCpuStepEventsApi *lq_cpu_step_events_api(const char *engine,uint32_t version);
#ifdef __cplusplus
}
#endif
#endif
