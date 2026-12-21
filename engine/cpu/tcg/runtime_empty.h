/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_RUNTIME_EMPTY_H
#define LQEMU_TCG_RUNTIME_EMPTY_H
/* Inventory-bound RR implementation. Same I/O thread and BQL for begin/done,
 * no CPU argument/fiber ever started, all graph users/producers retired.
 * Begin is terminal: between calls the caller runs qemu_cleanup exactly once.
 * Done records real I/O completion without a fictitious owner or fiber switch.
 * After done, runtime_shutdown can drain RCU and retire code/context storage.
 * Does not authorize unload, restart or cleanup of every QEMU/GLib root. */
int lq_tcg_empty_io_cleanup_begin(void);
int lq_tcg_empty_io_cleanup_done(void);
#endif
