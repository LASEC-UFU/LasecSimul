/* Periodic countdown state and transaction engine for the MCU runtime.
 * Implementation uses checked wide arithmetic and a single reload plan.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "hw/ptimer.h"
#include "hw/clock.h"
#include "migration/vmstate.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/qtest.h"

/* Private layout is owned here. Numeric field names are also used by the
 * component snapshot glue compiled in this unit; no external layout ABI. */
struct ptimer_state {
    ptimer_cb callback;
    void *callback_opaque;
    QEMUTimer *timer;
    uint64_t limit, delta;
    int64_t period, last_event, next_event;
    uint32_t period_frac;
    uint8_t enabled, policy_mask;
    bool in_transaction, need_reload;
};

/* Keep the host-rate limiter in period units, including integer truncation.
 * Applying a minimum to the final timeout changes both deadline and count. */
static bool owned_host_limited(ptimer_state *s, uint64_t count)
{
    return count && s->enabled==1 && !icount_enabled() && !qtest_enabled() &&
           (__uint128_t)count*s->period<10000;
}
static bool owned_duration(ptimer_state *s, uint64_t count, int64_t *ns)
{
    __uint128_t duration=(__uint128_t)count*s->period+(((__uint128_t)count*s->period_frac)>>32);
    if(owned_host_limited(s,count)) duration=(10000/count)*count;
    if(duration>INT64_MAX) return false;
    *ns=duration;return true;
}
static void owned_cancel(ptimer_state *s)
{
    timer_del(s->timer);s->enabled=0;s->need_reload=false;
}
static void owned_notify(ptimer_state *s) { s->callback(s->callback_opaque); }
static __uint128_t owned_read_quotient(uint64_t remaining, __uint128_t period)
{
    /* Match the observable conservative 64-bit precision of the interface.
     * Full 128-bit division can round a large fractional count differently
     * and incorrectly enter the zero-wrap slot. Round the divisor upward
     * to the precision available when scaling the remaining integer time. */
    uint64_t largest=MAX(remaining,(uint64_t)(period>>32));
    unsigned spare=__builtin_clzll(largest);
    if(spare>=32) return ((__uint128_t)remaining<<32)/period;
    uint64_t quantum=UINT64_C(1)<<(32-spare);
    __uint128_t rounded=(period+quantum-1)/quantum;
    return ((__uint128_t)remaining<<spare)/rounded;
}
static void owned_reload(ptimer_state *s, bool expiration, bool add_wrap)
{
    unsigned policy=s->policy_mask;
    if(!s->period && !s->period_frac) {owned_cancel(s);return;}
    bool immediate=!s->delta && !(policy&PTIMER_POLICY_NO_IMMEDIATE_TRIGGER) &&
                   (expiration || !(policy&PTIMER_POLICY_TRIGGER_ONLY_ON_DECREMENT));
    if(immediate) owned_notify(s);
    if(!s->enabled) return;
    if(!s->period && !s->period_frac) {owned_cancel(s);return;}
    if(!s->delta && !(policy&PTIMER_POLICY_NO_IMMEDIATE_RELOAD)) s->delta=s->limit;
    uint64_t count=s->delta;
    if(add_wrap && (policy&PTIMER_POLICY_WRAP_AFTER_ONE_PERIOD)) {
        if(count==UINT64_MAX) {owned_cancel(s);return;}
        ++count;
    }
    if(!count && s->enabled==1 && !s->limit && (policy&PTIMER_POLICY_CONTINUOUS_TRIGGER)) count=1;
    if(!count && !expiration && (policy&PTIMER_POLICY_NO_IMMEDIATE_TRIGGER)) count=1;
    if(!count && s->enabled==1 && s->limit && (policy&PTIMER_POLICY_NO_IMMEDIATE_RELOAD)) count=1;
    if(!count) {owned_cancel(s);return;}
    int64_t interval;
    if(!owned_duration(s,count,&interval)) {owned_cancel(s);return;}
    if(s->next_event<0 || interval>INT64_MAX-s->next_event) {owned_cancel(s);return;}
    s->last_event=s->next_event;s->next_event+=interval;
    timer_mod(s->timer,s->next_event);
}
static void ptimer_tick(void *opaque)
{
    ptimer_state *s=opaque;
    ptimer_transaction_begin(s);
    bool notify=true;
    if(s->enabled==2) {s->delta=0;s->enabled=0;}
    else {
        bool decrement=s->delta && s->limit;
        notify=decrement || (s->policy_mask&PTIMER_POLICY_NO_IMMEDIATE_TRIGGER);
        s->delta=s->limit;
        owned_reload(s,true,decrement);
    }
    if(notify) owned_notify(s);
    ptimer_transaction_commit(s);
}
uint64_t ptimer_get_count(ptimer_state *s)
{
    if(!s->enabled || !s->delta) return s->delta;
    int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    if(now>=s->next_event) return
        !!((s->policy_mask&PTIMER_POLICY_NO_COUNTER_ROUND_DOWN) && now!=s->last_event);
    __uint128_t period=((__uint128_t)s->period<<32)|s->period_frac;
    if(owned_host_limited(s,s->delta)) period=(__uint128_t)(10000/s->delta)<<32;
    if(!period) return 0;
    __uint128_t count=owned_read_quotient(s->next_event-now,period);
    if((s->policy_mask&PTIMER_POLICY_WRAP_AFTER_ONE_PERIOD) &&
       s->enabled==1 && s->delta==s->limit &&
       count==(__uint128_t)s->limit+(now==s->last_event)) return 0;
    if((s->policy_mask&PTIMER_POLICY_NO_COUNTER_ROUND_DOWN) && now!=s->last_event) ++count;
    return count>UINT64_MAX ? UINT64_MAX : count;
}
void ptimer_transaction_begin(ptimer_state *s)
{
    g_assert(!s->in_transaction);s->in_transaction=true;
}
void ptimer_transaction_commit(ptimer_state *s)
{
    g_assert(s->in_transaction);
    while(s->need_reload) {
        s->need_reload=false;
        if(s->enabled) {
            s->next_event=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
            owned_reload(s,false,false);
        }
    }
    s->in_transaction=false;
}
void ptimer_set_count(ptimer_state *s,uint64_t count)
{
    g_assert(s->in_transaction);s->delta=count;
    if(s->enabled) {s->need_reload=true;}
}
void ptimer_set_limit(ptimer_state *s,uint64_t limit,int reload)
{
    g_assert(s->in_transaction);s->limit=limit;
    if(reload) ptimer_set_count(s,limit);
}
uint64_t ptimer_get_limit(ptimer_state *s) { return s->limit; }
static void owned_period(ptimer_state *s,int64_t ns,uint32_t fraction)
{
    g_assert(s->in_transaction && ns>=0);
    if(s->enabled) s->delta=ptimer_get_count(s);
    s->period=ns;s->period_frac=fraction;
    if(s->enabled) {s->need_reload=true;}
}
void ptimer_set_period(ptimer_state *s,int64_t ns) { owned_period(s,ns,0); }
void ptimer_set_freq(ptimer_state *s,uint32_t hz)
{
    uint64_t period=hz ? (UINT64_C(1000000000)<<32)/hz : 0;
    owned_period(s,period>>32,(uint32_t)period);
}
void ptimer_set_period_from_clock(ptimer_state *s,const Clock *clock,unsigned divisor)
{
    __uint128_t period=(__uint128_t)clock_get(clock)*divisor;
    g_assert((period>>32)<=INT64_MAX);
    owned_period(s,period>>32,(uint32_t)period);
}
void ptimer_run(ptimer_state *s,int oneshot)
{
    g_assert(s->in_transaction);
    if(s->enabled) {s->enabled=oneshot ? 2 : 1;return;}
    s->enabled=oneshot ? 2 : 1;
    s->need_reload=true;
}
void ptimer_stop(ptimer_state *s)
{
    g_assert(s->in_transaction);
    if(s->enabled) {s->delta=ptimer_get_count(s);owned_cancel(s);}
}
ptimer_state *ptimer_init(ptimer_cb callback,void *opaque,uint8_t policy)
{
    g_assert(callback && !(policy&~UINT8_C(63)));
    g_assert(!((policy&PTIMER_POLICY_NO_IMMEDIATE_TRIGGER) && (policy&PTIMER_POLICY_TRIGGER_ONLY_ON_DECREMENT)));
    ptimer_state *s=g_new0(ptimer_state,1);
    s->callback=callback;s->callback_opaque=opaque;s->policy_mask=policy;
    s->timer=timer_new_ns(QEMU_CLOCK_VIRTUAL,ptimer_tick,s);return s;
}
void ptimer_free(ptimer_state *s) { timer_free(s->timer);g_free(s); }
const VMStateDescription vmstate_ptimer={
    .name="ptimer",.version_id=1,.minimum_version_id=1,
    .fields=(const VMStateField[]){
        VMSTATE_UINT8(enabled,ptimer_state),VMSTATE_UINT64(limit,ptimer_state),
        VMSTATE_UINT64(delta,ptimer_state),VMSTATE_UINT32(period_frac,ptimer_state),
        VMSTATE_INT64(period,ptimer_state),VMSTATE_INT64(last_event,ptimer_state),
        VMSTATE_INT64(next_event,ptimer_state),VMSTATE_TIMER_PTR(timer,ptimer_state),
        VMSTATE_END_OF_LIST()
    }
};
