/* Cooperative servicing of CPU work through I/O cleanup.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_STOP_PROTOCOL_H
#define LQEMU_STOP_PROTOCOL_H
unsigned lqemu_inproc_negotiate_stop_protocol(void);
bool lqemu_inproc_vcpu_quiescent(void);
void lqemu_inproc_io_cleanup_begin(void);
void lqemu_inproc_io_cleanup_done(void);
void lqemu_inproc_service_io_cleanup(void);
void lqemu_inproc_owner_detached(void);
bool lqemu_inproc_io_cleanup_synchronized(void);
#endif
