/* Owned CPU/common/ARM state application after bounded decoding.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "arm_restore_cpu.h"
#include "arm_checkpoint.h"
#include "arm_snapshot_internal.h"
#include "target/arm/cpu.h"
#include "target/arm/internals.h"
#include "target/arm/gtimer.h"
#include "exec/exec-all.h"
#include "exec/tb-flush.h"
#include "exec/breakpoint.h"
#include "sysemu/cpus.h"

int lq_tcg_arm_restore_cpu(LqTcgArmRunner *runner, const void *buf, size_t size)
{
    ARMv7MState *system;
    int status = lq_tcg_arm_snapshot_context(runner, &system);
    if (status) return status;
    CPUState *cpu = CPU(system->cpu);
    if (!cpu_work_list_empty(cpu)) return -EBUSY;
    g_autofree LqTcgArmCpuSnapshot *s = g_new0(LqTcgArmCpuSnapshot, 1);
    status = lq_tcg_arm_snapshot_cpu(runner, buf, size, s);
    if (status) return status;
    status = lq_tcg_arm_restore_cpu_plan_check(runner,s);
    if (status) return status;
    lq_tcg_arm_restore_cpu_plan_commit(runner,s);
    return 0;
}
int lq_tcg_arm_restore_cpu_plan_check(LqTcgArmRunner *runner, const LqTcgArmCpuSnapshot *s)
{
    if (!s) return -EINVAL;
    ARMv7MState *system;
    int status = lq_tcg_arm_snapshot_context(runner,&system);
    if (status) return status;
    if (cpu_work_list_empty(CPU(system->cpu)) == false) return -EBUSY;
    unsigned exception = s->m[10];
    if (exception == 7 || (exception >= 8 && exception <= 10) || exception == 13)
        return -EBADMSG;
    return 0;
}
static void checkpoint_cpu_apply(LqTcgArmRunner *runner,const LqTcgArmCpuSnapshot *s,bool keep_exit)
{
    CPUState *cpu = runner->io->cpu;
    ARMCPU *arm = ARM_CPU(cpu);
    CPUARMState *env = &arm->env;
    /* The fixed M4 grammar validated all sizes, arrays and model fields.
     * No parsing or failure-returning operation follows this boundary. */
    memcpy(env->regs, s->regs, sizeof(env->regs));
    memset(env->xregs, 0, sizeof(env->xregs));env->pc = 0;
    xpsr_write(env, s->xpsr, ~XPSR_EXCP);
    env->spsr = 0;
    memset(env->banked_spsr, 0, sizeof(env->banked_spsr));
    memset(env->banked_r13, 0, sizeof(env->banked_r13));
    memset(env->banked_r14, 0, sizeof(env->banked_r14));
    memset(env->usr_regs, 0, sizeof(env->usr_regs));
    memset(env->fiq_regs, 0, sizeof(env->fiq_regs));
    memset(env->elr_el, 0, sizeof(env->elr_el));
    memset(env->sp_el, 0, sizeof(env->sp_el));
    arm->cpreg_vmstate_array_len = 0;
    if (arm->gt_timer[GTIMER_PHYS]) timer_del(arm->gt_timer[GTIMER_PHYS]);
    if (arm->gt_timer[GTIMER_VIRT]) timer_del(arm->gt_timer[GTIMER_VIRT]);
    env->exclusive_addr = s->exclusive_addr;
    env->exclusive_val = s->exclusive_val;
    env->exclusive_high = s->exclusive_high;
    env->exception.syndrome = s->syndrome;
    env->exception.fsr = s->fsr;
    env->exception.vaddress = s->fault_address;
    arm->power_state = s->powered_off ? PSCI_OFF : PSCI_ON;
    env->v7m.vecbase[M_REG_NS] = s->m[0];
    env->v7m.basepri[M_REG_NS] = s->m[1];
    env->v7m.control[M_REG_NS] = s->m[2];
    env->v7m.ccr[M_REG_NS] = s->m[3];
    env->v7m.cfsr[M_REG_NS] = s->m[4];
    env->v7m.hfsr = s->m[5];env->v7m.dfsr = s->m[6];
    env->v7m.mmfar[M_REG_NS] = s->m[7];env->v7m.bfar = s->m[8];
    env->v7m.mpu_ctrl[M_REG_NS] = s->m[9];env->v7m.exception = s->m[10];
    env->v7m.faultmask[M_REG_NS] = s->faultmask;
    env->v7m.primask[M_REG_NS] = s->primask;
    memcpy(env->v7m.csselr, s->csselr, sizeof(s->csselr));
    env->v7m.scr[M_REG_NS] = s->scr;env->v7m.other_sp = s->other_sp;
    if (s->has_fpu) {
        for (unsigned i = 0; i < 32; ++i)
            for (unsigned j = 0; j < 2; ++j) env->vfp.zregs[i].d[j] = s->vfp_words[i * 2 + j];
        for (unsigned i = 0; i < 16; ++i)
            if (i != ARM_VFP_FPSCR) env->vfp.xregs[i] = s->vfp_xregs[i];
        vfp_set_fpscr(env, s->fpscr);
        memcpy(env->v7m.fpcar, s->m_fp, sizeof(env->v7m.fpcar));
        memcpy(env->v7m.fpccr, s->m_fp + 2, sizeof(env->v7m.fpccr));
        memcpy(env->v7m.fpdscr, s->m_fp + 4, sizeof(env->v7m.fpdscr));
        memcpy(env->v7m.cpacr, s->m_fp + 6, sizeof(env->v7m.cpacr));
        env->v7m.nsacr = s->m_fp[8];
    }
    env->pmsav7.rnr[M_REG_NS] = s->mpu_rnr;
    memcpy(env->pmsav7.drbar, s->mpu_base, s->mpu_regions * sizeof(uint32_t));
    memcpy(env->pmsav7.drsr, s->mpu_size, s->mpu_regions * sizeof(uint32_t));
    memcpy(env->pmsav7.dracr, s->mpu_access, s->mpu_regions * sizeof(uint32_t));
    env->irq_line_state = s->irq_line_state;
    env->halt_reason = s->halt_reason;env->event_register = s->event_register;
    cpu->halted = s->halted;cpu->exception_index = s->exception_index;
    cpu->crash_occurred = s->crash_occurred;
    qatomic_set(&cpu->interrupt_request, s->interrupt_request);
    cpu->watchpoint_hit = NULL;
    CPUWatchpoint *wp;
    QTAILQ_FOREACH(wp, &cpu->watchpoints, entry) wp->flags &= ~BP_WATCHPOINT_HIT;
    if(!keep_exit)qatomic_xchg(&runner->exit_requested, 0);
    runner->io->cycles = s->cycles;
    runner->io->granted = runner->io->retracted = 0;
    runner->io->mmio_exit = false;
    cpu->neg.icount_decr.u16.low = 0;cpu->icount_extra = cpu->icount_budget = 0;
    arm_rebuild_hflags(env);
    tlb_flush(cpu);if(!keep_exit)tb_flush(cpu);
}

void lq_tcg_arm_restore_cpu_plan_commit(LqTcgArmRunner *runner,const LqTcgArmCpuSnapshot *s)
{checkpoint_cpu_apply(runner,s,false);}
void lq_tcg_arm_checkpoint_cpu_commit(LqTcgArmRunner *runner,const LqTcgArmCpuSnapshot *s)
{checkpoint_cpu_apply(runner,s,true);}
