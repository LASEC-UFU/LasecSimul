/* Private terminal reset-root lifecycle. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_RUNTIME_RESET_H
#define LQEMU_RUNTIME_RESET_H
#include "qemu/typedefs.h"
struct ResettableContainer;
#include <stdbool.h>
typedef struct LqTcgResetContainerView {
    unsigned entries, reset_count;
    bool hold_pending, exit_pending;
    void *array; /* Borrowed diagnostic identity; no ownership transfer. */
} LqTcgResetContainerView;
void lq_tcg_reset_container_view(struct ResettableContainer *,LqTcgResetContainerView *);
unsigned lq_tcg_reset_handler_count(void (*)(void *),void *);
Object *lq_tcg_reset_handler_object(void (*)(void *),void *);
bool lq_tcg_rom_reset_ready(void);
Object *lq_tcg_rom_reset_object(void);
void lq_tcg_rom_reset_detach(void);
Object *lq_tcg_reset_root_peek(void);
bool lq_tcg_reset_root_closed(void);
/* Original owner + BQL after machine retirement. Refusals preserve output.
 * Success closes the singleton, releases its array, ROM callback and root (two QOM objects).
 * New reset operations after success violate the terminal contract. */
int lq_tcg_retire_reset_root(unsigned *);
#endif
