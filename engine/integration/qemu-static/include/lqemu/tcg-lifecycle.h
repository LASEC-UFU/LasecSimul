/* Experimental TCG release hooks. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_LIFECYCLE_H
#define LQEMU_TCG_LIFECYCLE_H
#include <stdbool.h>
#include <stddef.h>
bool lqemu_tcg_release_requested(void);
void lqemu_tcg_prepare_release(void);
void lqemu_tcg_unregister_jit(void);
size_t lqemu_tcg_release_code(void);
#endif
