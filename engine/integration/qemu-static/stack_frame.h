/* Native-only declarations. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_STACK_FRAME_H
#define LQ_STACK_FRAME_H
#include "stack_frame_api.h"
bool lq_test_stack_frame_allowed(CPUState *);
int lq_test_stack_frame_config(uint32_t,LqStackFrameStats *);
int lq_test_stack_frame_control(LqTcgArmInstance *,uint32_t,LqStackFrameStats *);
#endif
