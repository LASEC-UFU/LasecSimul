/* STM32 TIM2..5 nominal register/counter model (RM0090).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ST_TIMER_H
#define LQEMU_ST_TIMER_H
#include "lqemu/tick_clock.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqStTimer {
    LqTickClock clock;
    uint32_t mask,cr1,cr2,smcr,dier,sr,cnt,psc,arr,active_psc,active_arr,psc_count;
    uint32_t ccmr[2],ccer,ccr[4],active_ccr[4];
    bool oc_ref[4],oc_cleared[4];
    uint8_t ti_valid,ti_level;
    bool filter_valid[5],filter_level[5];
    uint32_t filter_sub[5],filter_count[5],capture_div[4],etr_div_count;
    bool etr_prescaled;
    uint64_t capture_at_ns[4];
    uint64_t encoder_ambiguous;
    uint8_t itr_valid,itr_level;
    uint64_t trgo_sequence;
    bool trgo_high,trgo_pending,trgo_overflow,trgo_observed;
    bool clocked,held_reset;
} LqStTimer;
/* Up/down count, PSC/ARR/CCR shadows, UG/URS/UDIS/OPM, four output compares,
 * frozen/active/inactive/toggle/forced/PWM1/PWM2, CCER polarity and IRQ levels.
 * Direct/paired input capture, all ICF samplers, ICPSC and overcapture.
 * Center-aligned CMS1/2/3, hardware DIR, update at both turning points.
 * TI1/TI2 external clock, reset/gated/trigger, encoder SMS1/2/3.
 * ETR polarity, ETPS before ETF, clock modes 1/2 and OCREF clear latch.
 * MMS0..7 TRGO and ITR control; external router owns wiring/order.
 * ITR-selected TRC captures bypass TI filters/polarity and retain ICxPSC.
 * No MSM synchronization delay or DMA. Simultaneous encoder transitions retain
 * CNT/DIR and increment encoder_ambiguous; no invented ordering.
 * Unsupported nonzero controls refuse; failures preserve state/outputs. */
bool lq_st_timer_init(LqStTimer *,unsigned bits,uint64_t origin_ns,uint64_t num,uint64_t den);
bool lq_st_timer_advance(LqStTimer *,uint64_t now_ns);
/* Advance old rate first. Rising reset clears registers while preserving the
 * free-running input phase; gating pauses counting, not the source oscillator. */
bool lq_st_timer_clock(LqStTimer *,uint64_t now_ns,uint64_t num,uint64_t den,bool gate,bool reset);
bool lq_st_timer_read(LqStTimer *,uint32_t offset,uint64_t now_ns,uint32_t *value);
bool lq_st_timer_write(LqStTimer *,uint32_t offset,uint32_t value,uint64_t now_ns);
bool lq_st_timer_irq(const LqStTimer *);
/* Set trgo_observed before clocking a connected producer. Unsubscribed
 * producers keep the existing lazy counter path. TRGO pulse strobes carry a sequence as well as a one-kernel-cycle level.
 * ITR delivery is a synchronous snapshot after counter advancement. */
bool lq_st_timer_trgo_level(const LqStTimer *);
bool lq_st_timer_itr(LqStTimer *,uint8_t valid,uint8_t levels,uint8_t pulses,uint64_t now_ns);
/* Accepted pad snapshot: bits 0..3 are TI1..4, bit 4 is ETR. No capture from provisional
 * solver levels. ICF=0 samples at fDTS; qualification is ordered after counter
 * advancement at a sampling edge. No additional silicon CDC latency model.
 * Binding a new input primes its current level without inventing an edge. */
bool lq_st_timer_uses_etr(const LqStTimer *);
bool lq_st_timer_inputs(LqStTimer *,uint8_t valid,uint8_t levels,uint64_t now_ns);
typedef struct LqStTimerOutput {bool enabled,high;} LqStTimerOutput;
LqStTimerOutput lq_st_timer_output(const LqStTimer *,unsigned channel);
/* Next interrupt/output/shadow boundary, with conservative update wakeups.
 * Silent counter ticks and multiple unobserved wraps are materialized lazily. */
bool lq_st_timer_deadline(const LqStTimer *,uint64_t *at_ns);
#ifdef __cplusplus
}
#endif
#endif
