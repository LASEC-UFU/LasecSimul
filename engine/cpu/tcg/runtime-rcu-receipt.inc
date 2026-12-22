/* Composed into native util/rcu.c; no guessed shutdown state.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_quiescence.h"
bool lq_tcg_rcu_retirement_open(void)
{ return !qatomic_load_acquire(&lq_rcu_stopping) && !qatomic_load_acquire(&lq_rcu_joined); }
