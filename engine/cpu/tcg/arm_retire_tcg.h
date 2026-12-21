/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_RETIRE_TCG_H
#define LQEMU_TCG_ARM_RETIRE_TCG_H
#include "qemu/typedefs.h"
/* One permanently stopped private CPU after owner-fiber return and AS
 * retirement. All other users/producers stopped, BQL held. Flushes global
 * TB/page/code-region state directly, without queueing work to a dead owner.
 * Not global TCG-context/JIT-storage disposal or runtime restart. */
int lq_tcg_retired_tb_flush(CPUState *);
#endif
