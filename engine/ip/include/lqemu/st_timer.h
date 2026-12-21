/* STM32 internal-clock update/counter subset (RM0090 TIM2..5).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ST_TIMER_H
#define LQEMU_ST_TIMER_H
#include "lqemu/tick_clock.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqStTimer {
    LqTickClock clock;
    uint32_t mask,cr1,dier,sr,cnt,psc,arr,active_psc,active_arr,psc_count;
    bool clocked,held_reset;
} LqStTimer;
/* Up/down count, PSC shadow, ARR preload, UG/URS/UDIS/OPM and update IRQ.
 * No capture/compare/PWM, external/slave/encoder clock, TRGO or DMA yet.
 * Unsupported nonzero controls refuse; failures preserve state/outputs. */
bool lq_st_timer_init(LqStTimer *,unsigned bits,uint64_t origin_ns,uint64_t num,uint64_t den);
bool lq_st_timer_advance(LqStTimer *,uint64_t now_ns);
/* Advance old rate first. Rising reset clears registers while preserving the
 * free-running input phase; gating pauses counting, not the source oscillator. */
bool lq_st_timer_clock(LqStTimer *,uint64_t now_ns,uint64_t num,uint64_t den,bool gate,bool reset);
bool lq_st_timer_read(LqStTimer *,uint32_t offset,uint64_t now_ns,uint32_t *value);
bool lq_st_timer_write(LqStTimer *,uint32_t offset,uint32_t value,uint64_t now_ns);
bool lq_st_timer_irq(const LqStTimer *);
/* Optimizes away silent wraps: schedule only a not-yet-asserted update IRQ.
 * Lazy advancement retains all counter/shadow/OPM effects without tick events. */
bool lq_st_timer_deadline(const LqStTimer *,uint64_t *at_ns);
#ifdef __cplusplus
}
#endif
#endif
