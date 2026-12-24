/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_XTENSA_CORE_CHIP_H
#define LQEMU_TCG_XTENSA_CORE_CHIP_H
#include "xtensa_core.h"
#include <stddef.h>
/* CPU plan from a validated immutable v3 image. Core id is an explicit
 * runtime slot, not a board setting inferred from descriptor strings.
 * No retained image pointers, graph writes or output mutation on refusal. */
int lq_tcg_xtensa_core_config_image(const void *,size_t,unsigned,LqTcgXtensaCoreConfig *);
int lq_tcg_xtensa_core_realize_image(LqTcgXtensaCore *,const void *,size_t,unsigned,Error **);
#endif
