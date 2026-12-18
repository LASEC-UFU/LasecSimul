/* Experimental RCU lifecycle hooks. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_RCU_LIFECYCLE_H
#define LQEMU_RCU_LIFECYCLE_H
void lqemu_rcu_attach_main(void);
void lqemu_rcu_detach_current(void);
int lqemu_rcu_stop_callbacks(void);
int lqemu_rcu_stop_callbacks_prepared(void (*prepare)(void));
bool lqemu_inproc_vcpu_exited(void);
#endif
