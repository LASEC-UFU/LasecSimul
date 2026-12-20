/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SNAPSHOT_H
#define LQEMU_TCG_ARM_SNAPSHOT_H
#include "arm_run.h"

#define LQ_TCG_ARM_SNAPSHOT_VERSION 1u
#define LQ_TCG_ARM_SNAPSHOT_HEADER 160u
#define LQ_TCG_ARM_SNAPSHOT_SECTIONS 5u

/* Save CPU/common, ARM, NVIC, SysTick and DWT; excludes RAM/flash and board
 * peripherals. Owner under BQL between slices, precise icount without replay.
 * buf=NULL queries size. A short buffer returns -ENOSPC and publishes needed;
 * all other errors preserve both outputs. Success publishes the entire blob.
 * Native VMState sections use big endian and a trailing zero sentinel.
 * This experimental format is producer/model-specific, not a migration ABI.
 * Loading and validating external blobs is not implemented by this component.
 */
int lq_tcg_arm_save(LqTcgArmRunner *runner, void *buf, size_t size, size_t *needed);
#endif
