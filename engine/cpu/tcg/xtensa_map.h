/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_XTENSA_MAP_H
#define LQEMU_TCG_XTENSA_MAP_H
#include "host_map.h"
/* Linked into the native Xtensa translation-fill at an exact source anchor.
 * Called only after successful native translation, before TLB installation.
 * Returns native protection cause; no translation/MPU/cache rules copied. */
int lq_tcg_xtensa_map_policy(CPUState *,uint32_t,uint32_t,int,MMUAccessType,unsigned *,uint32_t *);
bool lq_tcg_xtensa_map_policy_linked(void);
#endif
