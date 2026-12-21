/* Owned timer overflow policy: no wrapped or negative queue deadlines.
 * This is an owned safety contract, not a native overflow-behavior oracle.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "hw/ptimer.h"
#include "ptimer-test.h"

static void fired(void *opaque) { ++*(unsigned *)opaque; }
static void check(unsigned id,int64_t origin,uint64_t period,uint64_t count,
                  int64_t expected)
{
    unsigned callbacks=0;ptimer_test_time_ns=origin;
    ptimer_state *s=ptimer_init(fired,&callbacks,0);
    ptimer_transaction_begin(s);ptimer_set_period(s,period);
    ptimer_set_limit(s,count,1);ptimer_run(s,1);ptimer_transaction_commit(s);
    g_assert_cmpint(qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL),==,expected);
    g_assert_cmpuint(callbacks,==,0);
    ptimer_free(s);printf("safety %u passed\n",id);
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);qtest_allowed=true;
    for(unsigned i=0;i<QEMU_CLOCK_MAX;++i) main_loop_tlg.tl[i]=g_new0(QEMUTimerList,1);
    check(0,0,INT64_MAX,2,-1);
    check(1,1,INT64_MAX,1,-1);
    check(2,0,INT64_MAX,1,INT64_MAX);
    check(3,0,1,UINT64_MAX,-1);
    check(4,0,0,3,-1);
    check(5,0,1,INT64_MAX,INT64_MAX);
    check(6,INT64_MAX-1,1,1,INT64_MAX);
    unsigned callbacks=0;ptimer_test_time_ns=0;
    ptimer_state *s=ptimer_init(fired,&callbacks,PTIMER_POLICY_WRAP_AFTER_ONE_PERIOD);
    ptimer_transaction_begin(s);ptimer_set_freq(s,UINT32_MAX);
    ptimer_set_limit(s,UINT64_MAX,1);ptimer_run(s,0);ptimer_transaction_commit(s);
    uint64_t fixed=(UINT64_C(1000000000)<<32)/UINT32_MAX;
    int64_t expected=((__uint128_t)UINT64_MAX*fixed)>>32;
    g_assert_cmpint(qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL),==,expected);
    QEMUTimer *timer=main_loop_tlg.tl[QEMU_CLOCK_VIRTUAL]->active_timers.next;
    ptimer_test_time_ns=expected;timer_del(timer);timer->cb(timer->opaque);
    g_assert_cmpuint(callbacks,==,1);
    g_assert_cmpint(qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL),==,-1);
    ptimer_free(s);puts("safety 7 passed");
    puts("PTIMER_SAFETY_DONE cases=8");return 0;
}
