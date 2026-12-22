/* Private R01 experiment, not a product capability.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_CONTEXT_RETIRE_API_H
#define LQ_CONTEXT_RETIRE_API_H
#include "qemu/typedefs.h"
bool lq_context_group_as(CPUState *);
bool lq_context_group_terminal(CPUState *);
int lq_context_group_split_threads(CPUState *);
bool lq_context_group_maps_ready(void *);
#endif
