/* Additional observable transaction/callback traces, using the upstream mock
 * clock/queue only. No private ptimer fields. SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "hw/ptimer.h"
#include "ptimer-test.h"
typedef struct Trace { ptimer_state *timer;unsigned policy,variant,callbacks,action; } Trace;
static void sample(Trace *t,unsigned stage)
{
    printf("%u,%u,%u,%" PRId64 ",%" PRIu64 ",%" PRIu64 ",%" PRId64 ",%u\n",
        t->policy,t->variant,stage,ptimer_test_time_ns,ptimer_get_count(t->timer),ptimer_get_limit(t->timer),
        qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL),t->callbacks);
}
static void callback(void *opaque)
{
    Trace *t=opaque;++t->callbacks;sample(t,100+t->callbacks);
    if(t->action && t->callbacks==1) {
        if(t->action==1) {ptimer_set_count(t->timer,3);ptimer_set_period(t->timer,7);}
        else {ptimer_set_limit(t->timer,2,1);ptimer_run(t->timer,1);}
        sample(t,200+t->action);
    } else if(t->action && t->callbacks==2) ptimer_stop(t->timer);
}
static void advance(int64_t ns)
{
    int64_t end=ptimer_test_time_ns+ns;
    unsigned count=0;
    for(;;) {
        int64_t edge=qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL);
        if(edge<0 || edge>end) break;
        g_assert(++count<10000);ptimer_test_time_ns=edge;
        QEMUTimer *timer=main_loop_tlg.tl[QEMU_CLOCK_VIRTUAL]->active_timers.next;
        g_assert(timer && timer->expire_time==edge);timer_del(timer);timer->cb(timer->opaque);
    }
    ptimer_test_time_ns=end;
}
static void period(Trace *t)
{
    if(!t->variant) ptimer_set_period(t->timer,10);
    else ptimer_set_freq(t->timer,t->variant==1 ? 3000000 : 168000000);
}
static void scenario(unsigned policy,unsigned variant)
{
    ptimer_test_time_ns=0;Trace t={.policy=policy,.variant=variant};
    ptimer_state *s=ptimer_init(callback,&t,policy);t.timer=s;
    ptimer_transaction_begin(s);period(&t);ptimer_set_limit(s,7,0);ptimer_set_count(s,5);ptimer_transaction_commit(s);sample(&t,0);
    ptimer_transaction_begin(s);ptimer_run(s,1);sample(&t,1);ptimer_stop(s);sample(&t,2);ptimer_transaction_commit(s);sample(&t,3);
    ptimer_transaction_begin(s);ptimer_run(s,0);ptimer_transaction_commit(s);sample(&t,4);advance(1);sample(&t,5);
    ptimer_transaction_begin(s);ptimer_set_period(s,15);sample(&t,6);ptimer_set_period(s,20);sample(&t,7);ptimer_transaction_commit(s);sample(&t,8);
    advance(7);sample(&t,9);
    ptimer_transaction_begin(s);ptimer_set_count(s,9);sample(&t,10);ptimer_set_limit(s,3,1);sample(&t,11);ptimer_stop(s);sample(&t,12);ptimer_transaction_commit(s);sample(&t,13);
    ptimer_transaction_begin(s);ptimer_run(s,1);ptimer_transaction_commit(s);advance(3);sample(&t,14);
    ptimer_transaction_begin(s);period(&t);sample(&t,15);ptimer_set_count(s,4);sample(&t,16);ptimer_run(s,0);sample(&t,17);ptimer_transaction_commit(s);sample(&t,18);
    advance(23);sample(&t,19);ptimer_transaction_begin(s);ptimer_stop(s);ptimer_transaction_commit(s);advance(100);sample(&t,20);ptimer_free(s);
    for(unsigned action=1;action<=2;++action) {
        t.callbacks=0;t.action=action;t.timer=ptimer_init(callback,&t,policy);s=t.timer;
        ptimer_transaction_begin(s);ptimer_set_period(s,10);ptimer_set_limit(s,4,0);ptimer_set_count(s,3);ptimer_run(s,0);ptimer_transaction_commit(s);
        advance(200);sample(&t,20+action);ptimer_free(s);
    }
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    qtest_allowed=g_strcmp0(g_getenv("LQ_PTIMER_HOST_TIMER"),"1")!=0;
    for(unsigned i=0;i<QEMU_CLOCK_MAX;++i) main_loop_tlg.tl[i]=g_new0(QEMUTimerList,1);
    unsigned cases=0;
    for(unsigned p=0;p<64;++p) {
        if((p&PTIMER_POLICY_NO_IMMEDIATE_TRIGGER) && (p&PTIMER_POLICY_TRIGGER_ONLY_ON_DECREMENT)) continue;
        for(unsigned v=0;v<3;++v) {scenario(p,v);++cases;}
    }
    printf("PTIMER_TRACE_DONE cases=%u\n",cases);return 0;
}
