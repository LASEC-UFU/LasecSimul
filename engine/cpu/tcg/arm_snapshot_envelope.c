/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "hw/core/sysemu-cpu-ops.h"
#include "migration/vmstate.h"
#include "qemu/timer.h"
#include "arm_snapshot_internal.h"

int lq_tcg_arm_snapshot_envelope(LqTcgArmRunner *runner, const void *buf,
                                size_t size, LqTcgArmSnapshotView *view)
{
    if (!buf || !view) {
        return -EINVAL;
    }
    ARMv7MState *system;
    int status = lq_tcg_arm_snapshot_context(runner, &system);
    if (status) {
        return status;
    }
    if (size > UINT32_MAX) {
        return -E2BIG;
    }
    uintptr_t input = (uintptr_t)buf, output = (uintptr_t)view;
    if ((output >= input && output - input < size) ||
        (input >= output && input - output < sizeof(*view))) {
        return -EINVAL;
    }
    if (size < LQ_TCG_ARM_SNAPSHOT_HEADER) {
        return -EBADMSG;
    }
    const uint8_t *data = buf;
    if (memcmp(data, "LQARMSS\0", 8) || ldl_be_p(data + 12) != size ||
        ldl_be_p(data + 16) != LQ_TCG_ARM_SNAPSHOT_HEADER ||
        ldl_be_p(data + 20) != LQ_TCG_ARM_SNAPSHOT_SECTIONS ||
        ldl_be_p(data + 40) > HALT_WFE || ldl_be_p(data + 44) > 1 ||
        ldl_be_p(data + 48) > 1) {
        return -EBADMSG;
    }
    unsigned version = ldl_be_p(data + 8);
    if (version != LQ_TCG_ARM_SNAPSHOT_VERSION && version != LQ_TCG_ARM_SNAPSHOT_CORE_VERSION) {
        return -EPROTONOSUPPORT;
    }
    ARMCPU *arm = system->cpu;
    CPUState *cpu = CPU(arm);
    SysTickState *systick = &system->systick[M_REG_NS];
    uint8_t model[64] = {0};
    const char *name = object_get_typename(OBJECT(cpu));
    memcpy(model, name, strlen(name));
    if (memcmp(data + 96, model, sizeof(model)) ||
        ldl_be_p(data + 52) != system->nvic.num_irq ||
        ldl_be_p(data + 56) != system->nvic.num_prio_bits ||
        ldl_be_p(data + 60) != arm->pmsav7_dregion ||
        ldq_be_p(data + 64) != clock_get(systick->cpuclk) ||
        ldq_be_p(data + 72) != clock_get(systick->refclk) ||
        ldq_be_p(data + 80) != clock_get(system->dwt.cpuclk) ||
        ldq_be_p(data + 88) != arm->env.features) {
        return -EXDEV;
    }
    uint64_t saved_ns = ldq_be_p(data + 24);
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    if (now < 0 || saved_ns > (uint64_t)now) {
        return -ERANGE;
    }
    LqTcgClockSample saved_clock, current_clock;
    status = lq_tcg_clock_decode(data + 160, LQ_TCG_CLOCK_WIRE_SIZE, &saved_clock);
    if (status) {
        return status;
    }
    if ((uint64_t)saved_clock.reported_global_ns != saved_ns) {
        return -EBADMSG;
    }
    status = lq_tcg_clock_capture(cpu, &current_clock);
    if (status) {
        return status;
    }
    if (saved_clock.mode != current_clock.mode ||
        saved_clock.legacy_period_ps != current_clock.legacy_period_ps ||
        saved_clock.own.hz != current_clock.own.hz ||
        saved_clock.own.period_num != current_clock.own.period_num) {
        return -EXDEV;
    }
    LqTcgArmSnapshotView candidate = {
        .data = data, .size = size, .saved_ns = saved_ns,
        .cycles = ldq_be_p(data + 32), .shift_ns = now - (int64_t)saved_ns,
        .halt_reason = ldl_be_p(data + 40),
        .event_register = ldl_be_p(data + 44),
        .crash_occurred = ldl_be_p(data + 48),
        .core_timer = version == LQ_TCG_ARM_SNAPSHOT_CORE_VERSION,
        .clock = saved_clock,
    };
    const VMStateDescription *descs[] = {
        &vmstate_cpu_common, CPU_GET_CLASS(cpu)->sysemu_ops->legacy_vmsd,
        DEVICE_GET_CLASS(&system->nvic)->vmsd, DEVICE_GET_CLASS(systick)->vmsd,
        DEVICE_GET_CLASS(&system->dwt)->vmsd,
    };
    size_t at = LQ_TCG_ARM_SNAPSHOT_HEADER;
    for (unsigned i = 0; i < LQ_TCG_ARM_SNAPSHOT_SECTIONS; ++i) {
        if (size - at < 16 || ldl_be_p(data + at) != i + 1 ||
            ldl_be_p(data + at + 12)) {
            return -EBADMSG;
        }
        uint32_t section_version = i == 3 && candidate.core_timer ?
                                  LQ_TCG_ARM_SYSTICK_CORE_VERSION : descs[i] ? descs[i]->version_id : 0;
        if (!section_version || ldl_be_p(data + at + 4) != section_version) {
            return -EPROTONOSUPPORT;
        }
        uint32_t length = ldl_be_p(data + at + 8);
        if (!length || length > size - at - 16 || data[at + 15 + length]) {
            return -EBADMSG;
        }
        candidate.sections[i] = (LqTcgArmSnapshotSection) {
            .data = data + at + 16, .size = length,
            .version = ldl_be_p(data + at + 4), .tag = i + 1,
        };
        at += 16 + length;
    }
    if (at != size) {
        return -EBADMSG;
    }
    *view = candidate;
    return 0;
}
