/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SLICE_H
#define LQEMU_TCG_ARM_SLICE_H
#include "arm_run.h"

/* Complete prepare/execute/process transaction on an initialized ARM runner.
 * Owner outside BQL, between native pairs, precise icount without replay.
 * The caller keeps CPU/IO/runner alive and excludes lifecycle changes.
 * Admitted CPU work (including address-space commits) runs under BQL before
 * preparing. Its callbacks obey the same lifetime exclusion. Native timer
 * allowance and limit are both upper bounds. No idle advance or direct
 * timer dispatch is performed. Zero budget executes no instruction.
 * Success (0) publishes a known stop; 1 publishes an explicit unresolved
 * native service. Both close the pair, including unused allowance. Negative
 * refusal preserves output. Entry refusals do not prepare a native pair.
 * Completion returns outside BQL, with native counters clear. Clock/event
 * publication, service policy and the public CPU factory remain separate.
 */
int lq_tcg_arm_run_slice(LqTcgArmRunner *, uint64_t limit,
                         int (*execute)(CPUState *), LqTcgArmRunResult *);
#endif
