/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_IO_ADMISSION_H
#define LQEMU_TCG_IO_ADMISSION_H
#include "host_io.h"
#include "lqemu/cpu_io_admission.h"
typedef struct LqTcgIoAdmissionScope {
    LqTcgHostIo *io;
    LqCpuIoAdmissionState *state;
} LqTcgIoAdmissionScope;
/* State belongs to its instance. Enter/leave are paired on the CPU owner,
 * around the complete slice, outside BQL; no pointer survives leave(). */
int lq_tcg_io_admission_init(LqCpuIoAdmissionState *);
int lq_tcg_io_admission_configure(LqCpuIoAdmissionState *,const LqCpuIoAdmissionConfig *,LqCpuIoAdmissionState *);
int lq_tcg_io_admission_enter(LqTcgIoAdmissionScope *,LqTcgHostIo *,LqCpuIoAdmissionState *);
void lq_tcg_io_admission_leave(LqTcgIoAdmissionScope *);
bool lq_tcg_io_admission_accepts(LqTcgHostRegion *,hwaddr,unsigned,unsigned);
#endif
