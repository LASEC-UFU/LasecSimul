/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "stack_frame.h"
typedef struct {uint32_t mode;LqStackFrameStats *out;} StackFrameControl;
static int stack_frame_control_call(LqTcgArmInstance *in,void *opaque)
{StackFrameControl *c=opaque;return lq_test_stack_frame_control(in,c->mode,c->out);}
static int stack_frame_control(LqCpu *cpu,uint32_t mode,LqStackFrameStats *out)
{
    if(!cpu || !out)return -EINVAL;
    if(!cpu->ready)return -EBUSY;
    StackFrameControl call={mode,out};return lq_tcg_arm_runtime_call(cpu->runtime,stack_frame_control_call,&call);
}
const LqStackFrameApi *lq_test_stack_frame_api(uint32_t);
const LqStackFrameApi *lq_test_stack_frame_api(uint32_t version)
{static const LqStackFrameApi api={sizeof(api),1,stack_frame_control};return version==1?&api:NULL;}
