/* Native-owner-only frame. No foreign layout or portable snapshot ABI.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_COMPACT_FRAME_H
#define LQ_COMPACT_FRAME_H
#include "arm_snapshot_internal.h"
#include "arm_restore.h"
typedef struct CheckpointPrefix {CPUARMState cpu;NVICState nvic;} CheckpointPrefix;
typedef struct CompactFrame {
    struct {uint64_t cycles;int halted,exception_index;uint32_t interrupt_request;bool crash_occurred;} cpu;
    CheckpointPrefix origin;
    LqTcgControllerSnapshot controllers;
    LqTcgClockSample saved_clock;
    unsigned mpu_regions,power_state;
    uint32_t mpu[3][16];
    Clock *clock[3];ptimer_state *ptimer;
    uint32_t pending_service,control_requests;
} CompactFrame;
void lq_compact_nvic_commit(NVICState *,const NVICState *);
#endif
