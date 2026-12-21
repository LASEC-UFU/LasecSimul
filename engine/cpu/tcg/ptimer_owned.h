/* MCU countdown compatibility interface. No private implementation layout.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef PTIMER_H
#define PTIMER_H
#include "qemu/timer.h"
#define PTIMER_POLICY_LEGACY 0u
#define PTIMER_POLICY_WRAP_AFTER_ONE_PERIOD 0x01u
#define PTIMER_POLICY_CONTINUOUS_TRIGGER 0x02u
#define PTIMER_POLICY_NO_IMMEDIATE_TRIGGER 0x04u
#define PTIMER_POLICY_NO_IMMEDIATE_RELOAD 0x08u
#define PTIMER_POLICY_NO_COUNTER_ROUND_DOWN 0x10u
#define PTIMER_POLICY_TRIGGER_ONLY_ON_DECREMENT 0x20u
typedef struct ptimer_state ptimer_state;
typedef void (*ptimer_cb)(void *);
ptimer_state *ptimer_init(ptimer_cb,void *,uint8_t);
void ptimer_free(ptimer_state *);
void ptimer_transaction_begin(ptimer_state *);
void ptimer_transaction_commit(ptimer_state *);
void ptimer_set_period(ptimer_state *,int64_t);
void ptimer_set_period_from_clock(ptimer_state *,const Clock *,unsigned);
void ptimer_set_freq(ptimer_state *,uint32_t);
uint64_t ptimer_get_count(ptimer_state *);
uint64_t ptimer_get_limit(ptimer_state *);
void ptimer_set_count(ptimer_state *,uint64_t);
void ptimer_set_limit(ptimer_state *,uint64_t,int);
void ptimer_run(ptimer_state *,int);
void ptimer_stop(ptimer_state *);
extern const VMStateDescription vmstate_ptimer;
#define VMSTATE_PTIMER(field,state) VMSTATE_STRUCT_POINTER_V(field,state,1,vmstate_ptimer,ptimer_state)
#define VMSTATE_PTIMER_ARRAY(field,state,count) VMSTATE_ARRAY_OF_POINTER_TO_STRUCT(field,state,count,0,vmstate_ptimer,ptimer_state)
#endif
