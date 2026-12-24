/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_XTENSA_RUNTIME_H
#define LQEMU_TCG_XTENSA_RUNTIME_H
#include "xtensa_instance.h"
typedef struct LqTcgXtensaRuntime LqTcgXtensaRuntime;
/* Fixed single-core, direct owner, precise rational clock. One native boot
 * per loaded provider/process. Activation pins native module/global state;
 * close retires CPU/maps and detaches owner RCU, never promises unload/reboot.
 * All users excluded at final close; host/buffers live until success. */
int lq_tcg_xtensa_runtime_new(const void *,size_t,const LqCpuHost *,LqTcgXtensaRuntime **);
int lq_tcg_xtensa_runtime_start(LqTcgXtensaRuntime *);
int lq_tcg_xtensa_runtime_close(LqTcgXtensaRuntime **);
int lq_tcg_xtensa_runtime_instance(LqTcgXtensaRuntime *,LqTcgXtensaInstance **);
bool lq_tcg_xtensa_runtime_request_exit(LqTcgXtensaRuntime *);
/* Native RCU composition: constructor deferred until explicit activation;
 * that owner registration is removed after all instance receipts complete. */
int lq_tcg_xtensa_rcu_start(void);
int lq_tcg_xtensa_rcu_release(void);
#endif
