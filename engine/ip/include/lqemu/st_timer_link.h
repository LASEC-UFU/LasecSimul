/* Transactional nominal TIM2..5 TRGO/ITR group.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ST_TIMER_LINK_H
#define LQEMU_ST_TIMER_LINK_H
#include "lqemu/st_timer.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LQ_ST_TIMER_LINK_MAX 4
#define LQ_ST_TIMER_LINK_ROUTES 16
typedef struct LqStTimerRoute {uint8_t source,target,input;} LqStTimerRoute;
typedef struct LqStTimerLink {
    LqStTimer timer[LQ_ST_TIMER_LINK_MAX];
    LqStTimerRoute route[LQ_ST_TIMER_LINK_ROUTES];
    uint64_t sequence[LQ_ST_TIMER_LINK_MAX],now;
    bool level[LQ_ST_TIMER_LINK_MAX];
    unsigned count,route_count;
} LqStTimerLink;
bool lq_st_timer_link_init(LqStTimerLink *,unsigned count,const unsigned *bits,uint64_t origin,uint64_t num,uint64_t den);
/* Install immutable metadata wiring before execution; no self/duplicate ITR.
 * Different timers may have reverse routes. Nonconvergent zero-time feedback
 * is rejected transactionally, rather than inventing delays or edge order. */
bool lq_st_timer_link_route(LqStTimerLink *,unsigned source,unsigned target,unsigned input);
bool lq_st_timer_link_advance(LqStTimerLink *,uint64_t now);
bool lq_st_timer_link_read(LqStTimerLink *,unsigned slot,uint32_t reg,uint64_t now,uint32_t *value);
bool lq_st_timer_link_write(LqStTimerLink *,unsigned slot,uint32_t reg,uint32_t value,uint64_t now);
bool lq_st_timer_link_inputs(LqStTimerLink *,const uint8_t *valid,const uint8_t *levels,uint64_t now);
bool lq_st_timer_link_clock(LqStTimerLink *,uint64_t now,uint64_t num,uint64_t den,uint32_t gates,uint32_t resets);
bool lq_st_timer_link_deadline(const LqStTimerLink *,uint64_t *at);
#ifdef __cplusplus
}
#endif
#endif
