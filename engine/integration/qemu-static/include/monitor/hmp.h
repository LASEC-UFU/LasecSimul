/* Transitional declarations for mixed QMP/device files in the no-HMP profile.
 * No command parser, tables or interactive console. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_NO_HMP_COMPAT_H
#define LQEMU_NO_HMP_COMPAT_H
#include "qemu/typedefs.h"
#include "qemu/readline.h"
#include <stdbool.h>
bool hmp_handle_error(Monitor *, Error *);
void hmp_info_qtree(Monitor *, const QDict *);
void hmp_info_qdm(Monitor *, const QDict *);
void hmp_device_add(Monitor *, const QDict *);
void hmp_device_del(Monitor *, const QDict *);
void device_add_completion(ReadLineState *, int, const char *);
void device_del_completion(ReadLineState *, int, const char *);
void hmp_info_pci(Monitor *, const QDict *);
void hmp_pcie_aer_inject_error(Monitor *, const QDict *);
void hmp_info_replay(Monitor *, const QDict *);
void hmp_replay_break(Monitor *, const QDict *);
void hmp_replay_delete_break(Monitor *, const QDict *);
void hmp_replay_seek(Monitor *, const QDict *);
void hmp_info_dirty_rate(Monitor *, const QDict *);
void hmp_calc_dirty_rate(Monitor *, const QDict *);
void hmp_set_vcpu_dirty_limit(Monitor *, const QDict *);
void hmp_cancel_vcpu_dirty_limit(Monitor *, const QDict *);
void hmp_info_vcpu_dirty_limit(Monitor *, const QDict *);
#endif
