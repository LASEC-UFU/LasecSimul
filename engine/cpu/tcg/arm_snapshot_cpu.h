/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SNAPSHOT_CPU_H
#define LQEMU_TCG_ARM_SNAPSHOT_CPU_H
#include "arm_snapshot.h"

typedef struct LqTcgArmCpuSnapshot {
    uint64_t cycles, saved_ns;
    uint32_t halted, interrupt_request, irq_line_state;
    int32_t exception_index;
    uint32_t halt_reason, event_register, crash_occurred, powered_off;
    uint32_t regs[16], xpsr;
    uint64_t exclusive_addr, exclusive_val, exclusive_high;
    uint32_t syndrome, fsr;
    uint64_t fault_address;
    uint32_t m[11], faultmask, primask, csselr[2], scr, other_sp;
    bool has_fpu;
    uint64_t vfp_words[64];
    uint32_t vfp_xregs[16], fpscr, m_fp[9];
    uint32_t mpu_regions, mpu_rnr;
    uint32_t mpu_base[16], mpu_size[16], mpu_access[16];
    size_t common_size, arm_size;
    uint8_t common_bytes[128], arm_bytes[8192];
} LqTcgArmCpuSnapshot;

/* Bounded Cortex-M4 CPU/common and ARM-v22 decoder. Uses explicit model
 * grammar and selected register invariants, never native load callbacks.
 * Output owns both decoded values and copies of the validated CPU sections;
 * refusals preserve it. Input is immutable during the call, without overlap.
 * Controller validation, aggregate temporal/IRQ consistency and application
 * are separate requirements: success is NOT authorization for a full load.
 */
int lq_tcg_arm_snapshot_cpu(LqTcgArmRunner *runner, const void *buf,
                           size_t size, LqTcgArmCpuSnapshot *out);
#endif
