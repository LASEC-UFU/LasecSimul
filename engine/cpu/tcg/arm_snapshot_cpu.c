/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "target/arm/cpu-features.h"
#include "arm_snapshot_internal.h"
#include "arm_snapshot_cpu.h"

typedef struct CpuReader {
    const uint8_t *data;
    size_t left;
    int error;
} CpuReader;

static const uint8_t *take(CpuReader *r, size_t size)
{
    if (r->error || size > r->left) {
        r->error = -EBADMSG;
        return NULL;
    }
    const uint8_t *data = r->data;
    r->data += size;
    r->left -= size;
    return data;
}

static uint64_t number(CpuReader *r, unsigned size)
{
    const uint8_t *p = take(r, size);
    if (!p) {
        return 0;
    }
    switch (size) {
    case 1: return *p;
    case 4: return ldl_be_p(p);
    case 8: return ldq_be_p(p);
    default: g_assert_not_reached();
    }
}

static int zeroes(CpuReader *r, size_t size)
{
    const uint8_t *p = take(r, size);
    if (!p) {
        return r->error;
    }
    for (size_t i = 0; i < size; ++i) {
        if (p[i]) {
            return -EBADMSG;
        }
    }
    return 0;
}

static bool next_is(CpuReader *r, const char *name)
{
    size_t n = strlen(name);
    return !r->error && r->left >= n + 6 && r->data[0] == 5 &&
           r->data[1] == n && !memcmp(r->data + 2, name, n);
}

static int subsection(CpuReader *r, const char *name, unsigned version)
{
    size_t n = strlen(name);
    if (!next_is(r, name)) {
        return -EBADMSG;
    }
    take(r, n + 2);
    return number(r, 4) == version ? 0 : -EPROTONOSUPPORT;
}

static int finish(CpuReader *r)
{
    return number(r, 1) || r->left || r->error ? -EBADMSG : 0;
}

static bool known_exception(uint32_t value)
{
    if (value >= EXCP_INTERRUPT && value <= EXCP_ATOMIC) {
        return true;
    }
    switch (value) {
    case EXCP_UDEF: case EXCP_SWI: case EXCP_PREFETCH_ABORT:
    case EXCP_DATA_ABORT: case EXCP_IRQ: case EXCP_BKPT:
    case EXCP_EXCEPTION_EXIT: case EXCP_SEMIHOST: case EXCP_NOCP:
    case EXCP_INVSTATE: case EXCP_LAZYFP: case EXCP_UNALIGNED:
    case EXCP_DIVBYZERO:
        return true;
    default:
        return false;
    }
}

static int read_common(CpuReader *r, const LqTcgArmSnapshotView *view,
                       LqTcgArmCpuSnapshot *state)
{
    state->halted = number(r, 4);
    state->interrupt_request = number(r, 4);
    state->exception_index = -1;
    if (r->error || state->halted > 1 ||
        (state->interrupt_request & ~(CPU_INTERRUPT_HARD | CPU_INTERRUPT_EXITTB |
                                     CPU_INTERRUPT_HALT | CPU_INTERRUPT_DEBUG |
                                     CPU_INTERRUPT_RESET))) {
        return -EBADMSG;
    }
    if (next_is(r, "cpu_common/exception_index")) {
        int status = subsection(r, "cpu_common/exception_index", 1);
        if (status) {
            return status;
        }
        uint32_t exception = number(r, 4);
        if (r->error || !known_exception(exception)) {
            return -EBADMSG;
        }
        state->exception_index = exception;
    }
    if (view->crash_occurred) {
        int status = subsection(r, "cpu_common/crash_occurred", 1);
        if (status) {
            return status;
        }
        if (number(r, 1) != 1) {
            return -EBADMSG;
        }
    }
    return finish(r);
}

static int read_base(CpuReader *r, LqTcgArmCpuSnapshot *state)
{
    for (unsigned i = 0; i < 16; ++i) {
        state->regs[i] = number(r, 4);
    }
    /* A64 register file and PC are unused by this M4 producer. */
    int status = zeroes(r, 32 * 8 + 8);
    if (status) {
        return status;
    }
    state->xpsr = number(r, 4);
    uint32_t psr_mask = XPSR_NZCV | XPSR_Q | XPSR_GE | XPSR_IT | XPSR_T;
    if (r->error || state->regs[15] & 1 || state->regs[13] & 3 ||
        state->xpsr & ~psr_mask) {
        return -EBADMSG;
    }
    /* A/R-profile SPSR and banked/EL registers, then the cpreg array count.
     * The live M4 has zero cpregs. Reject a count instead of trusting it to
     * select variable arrays or allocating/dereferencing incoming pointers.
     */
    status = zeroes(r, 4 + 8*8 + 8*4 + 8*4 + 5*4 + 5*4 + 4*8 + 4*8 + 4);
    if (status) {
        return status;
    }
    state->exclusive_addr = number(r, 8);
    state->exclusive_val = number(r, 8);
    state->exclusive_high = number(r, 8);
    if (state->exclusive_addr != UINT64_MAX && state->exclusive_addr > UINT32_MAX) {
        return -EBADMSG;
    }
    status = zeroes(r, 8);
    if (status) {
        return status;
    }
    state->syndrome = number(r, 4);
    state->fsr = number(r, 4);
    state->fault_address = number(r, 8);
    if (number(r, 8) != UINT64_MAX || number(r, 8) != UINT64_MAX) {
        return -EBADMSG;
    }
    state->powered_off = number(r, 1);
    return r->error || state->powered_off > 1 ? -EBADMSG : 0;
}

static int read_vfp(CpuReader *r, ARMCPU *live, LqTcgArmCpuSnapshot *state)
{
    int status = subsection(r, "cpu/vfp", 3);
    if (status) {
        return status;
    }
    for (unsigned i = 0; i < 64; ++i) {
        state->vfp_words[i] = number(r, 8);
    }
    state->vfp_xregs[0] = number(r, 4);
    for (unsigned i = 2; i < 16; ++i) {
        state->vfp_xregs[i] = number(r, 4);
    }
    state->fpscr = number(r, 4);
    uint32_t mask = FPSR_NZCVQC_MASK | FPSR_CEXC_MASK | FPCR_AHP |
                    FPCR_DN | FPCR_FZ | FPCR_RMODE_MASK;
    if (cpu_isar_feature(any_fp16, live)) {
        mask |= FPCR_FZ16;
    }
    return r->error || (state->fpscr & ~mask) ? -EBADMSG : 0;
}

static int read_m(CpuReader *r, ARMCPU *live, unsigned num_irq,
                  LqTcgArmCpuSnapshot *state)
{
    int status = subsection(r, "cpu/m", 4);
    if (status) {
        return status;
    }
    for (unsigned i = 0; i < 11; ++i) {
        state->m[i] = number(r, 4);
    }
    if (r->error || (state->m[0] & 0x7f) || state->m[1] > 255 ||
        (state->m[2] & ~(state->has_fpu ? 7u : 3u)) ||
        (state->m[9] & ~7u) || state->m[10] >= num_irq || state->m[10] == 1) {
        return -EBADMSG;
    }
    status = subsection(r, "cpu/m/faultmask-primask", 1);
    if (status) {
        return status;
    }
    state->faultmask = number(r, 4);
    state->primask = number(r, 4);
    if (state->faultmask > 1 || state->primask > 1) {
        return -EBADMSG;
    }
    if (!arm_v7m_csselr_razwi(live)) {
        status = subsection(r, "cpu/m/csselr", 1);
        if (status) {
            return status;
        }
        state->csselr[0] = number(r, 4);
        state->csselr[1] = number(r, 4);
        if (state->csselr[0] > R_V7M_CSSELR_INDEX_MASK ||
            state->csselr[1] > R_V7M_CSSELR_INDEX_MASK) {
            return -EBADMSG;
        }
    }
    status = subsection(r, "cpu/m/scr", 1);
    if (status) {
        return status;
    }
    state->scr = number(r, 4);
    status = subsection(r, "cpu/m/other-sp", 1);
    if (status) {
        return status;
    }
    state->other_sp = number(r, 4);
    if ((state->scr & ~0x16u) || (state->other_sp & 3)) {
        return -EBADMSG;
    }
    if (state->has_fpu) {
        status = subsection(r, "cpu/m/fp", 1);
        if (status) {
            return status;
        }
        for (unsigned i = 0; i < 9; ++i) {
            state->m_fp[i] = number(r, 4);
        }
        if ((state->m_fp[0] | state->m_fp[1]) & 7) {
            return -EBADMSG;
        }
    }
    return r->error;
}

static int read_tail(CpuReader *r, const LqTcgArmSnapshotView *view,
                     LqTcgArmCpuSnapshot *state)
{
    int status = subsection(r, "cpu/pmsav7-rnr", 1);
    if (status) {
        return status;
    }
    state->mpu_rnr = number(r, 4);
    if (state->mpu_rnr >= state->mpu_regions) {
        return -EBADMSG;
    }
    status = subsection(r, "cpu/pmsav7", 1);
    if (status) {
        return status;
    }
    for (unsigned i = 0; i < state->mpu_regions; ++i) {
        state->mpu_base[i] = number(r, 4);
        if (state->mpu_base[i] & 31) return -EBADMSG;
    }
    for (unsigned i = 0; i < state->mpu_regions; ++i) {
        state->mpu_size[i] = number(r, 4);
        if (state->mpu_size[i] & ~0xff3fu) return -EBADMSG;
    }
    for (unsigned i = 0; i < state->mpu_regions; ++i) {
        state->mpu_access[i] = number(r, 4);
        if (state->mpu_access[i] & ~0x173fu) return -EBADMSG;
    }
    status = subsection(r, "cpu/irq-line-state", 1);
    if (status) {
        return status;
    }
    state->irq_line_state = number(r, 4);
    if ((state->irq_line_state & ~CPU_INTERRUPT_HARD) ||
        state->irq_line_state != (state->interrupt_request & CPU_INTERRUPT_HARD)) {
        return -EBADMSG;
    }
    if (view->event_register) {
        status = subsection(r, "cpu/event", 1);
        if (status) {
            return status;
        }
        if (number(r, 1) != 1) return -EBADMSG;
    }
    return finish(r);
}

int lq_tcg_arm_snapshot_cpu_view(ARMv7MState *system,const LqTcgArmSnapshotView *view,LqTcgArmCpuSnapshot *out)
{
    int status=0;
    ARMCPU *live = system->cpu;
    if (strcmp(object_get_typename(OBJECT(live)), "cortex-m4-arm-cpu") ||
        live->cpreg_array_len || !live->pmsav7_dregion || live->pmsav7_dregion > 16) {
        return -ENOTSUP;
    }
    LqTcgArmCpuSnapshot state = {
        .cycles = view->cycles, .saved_ns = view->saved_ns,
        .halt_reason = view->halt_reason, .event_register = view->event_register,
        .crash_occurred = view->crash_occurred,
        .has_fpu = cpu_isar_feature(aa32_vfp_simd, live),
        .mpu_regions = live->pmsav7_dregion,
        .common_size = view->sections[0].size, .arm_size = view->sections[1].size,
    };
    if (state.common_size > sizeof(state.common_bytes) || state.arm_size > sizeof(state.arm_bytes)) return -E2BIG;
    CpuReader common = {view->sections[0].data, state.common_size, 0};
    status = read_common(&common, view, &state);
    CpuReader arm = {view->sections[1].data, state.arm_size, 0};
    if (!status) status = read_base(&arm, &state);
    if (!status && state.has_fpu) status = read_vfp(&arm, live, &state);
    if (!status) status = read_m(&arm, live, system->nvic.num_irq, &state);
    if (!status) status = read_tail(&arm, view, &state);
    if (!status && (state.powered_off != (state.halt_reason == HALT_PSCI) ||
                    (state.powered_off && !state.halted) ||
                    (!state.halted && state.halt_reason != NOT_HALTED))) status = -EBADMSG;
    if (!status) {
        memcpy(state.common_bytes, view->sections[0].data, state.common_size);
        memcpy(state.arm_bytes, view->sections[1].data, state.arm_size);
        *out = state;
    }
    return status;
}

int lq_tcg_arm_snapshot_cpu(LqTcgArmRunner *runner, const void *buf,
                           size_t size, LqTcgArmCpuSnapshot *out)
{
    if (!out) return -EINVAL;
    LqTcgArmSnapshotView view;
    int status = lq_tcg_arm_snapshot_envelope(runner, buf, size, &view);
    if (status) return status;
    uintptr_t input = (uintptr_t)buf, output = (uintptr_t)out;
    if ((output >= input && output - input < size) ||
        (input >= output && input - output < sizeof(*out))) return -EINVAL;
    ARMv7MState *system;
    status = lq_tcg_arm_snapshot_context(runner, &system);
    if (status) return status;
    return lq_tcg_arm_snapshot_cpu_view(system,&view,out);
}
