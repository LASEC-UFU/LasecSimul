/* Native receipts for empty-owner teardown before RCU shutdown.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_RUNTIME_QUIESCENCE_H
#define LQEMU_RUNTIME_QUIESCENCE_H
#include <stdbool.h>
/* Inspect the actual RR empty-I/O phase under BQL, without starting it. */
bool lq_tcg_empty_io_cleanup_complete(void);
/* Monotonic native RCU stop flags. Serialize lifecycle operations with BQL. */
bool lq_tcg_rcu_retirement_open(void);
#endif
