/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "stack_frame.h"
bool lq_test_stack_frame_allowed(CPUState *cpu)
{
    LqTcgArmInstance *in=lq_owned_mmio_current;
    return in && in->cpu==cpu && in->phase==LQ_ARM_INSTANCE_READY &&
        current_cpu==cpu && qemu_cpu_is_self(cpu) && bql_locked() &&
        qatomic_read(&cpu->running) && first_cpu==cpu && !CPU_NEXT(cpu) &&
        !arm_checkpoint && !lq_live_memory_bound(cpu);
}
int lq_test_stack_frame_control(LqTcgArmInstance *in,uint32_t mode,LqStackFrameStats *out)
{
    int status=operation_begin(in);if(status)return status;
    if(first_cpu!=in->cpu || CPU_NEXT(in->cpu) || arm_checkpoint || lq_live_memory_bound(in->cpu))status=-EBUSY;
    else status=lq_test_stack_frame_config(mode,out);
    bql_unlock();return status;
}
