/* Public timer observations over wide, representable integer/fractional ranges.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "hw/ptimer.h"
#include "ptimer-test.h"

typedef struct Range {
    ptimer_state *timer;
    unsigned id, callbacks;
} Range;

static void fired(void *opaque) { ++((Range *)opaque)->callbacks; }
static void sample(Range *r, unsigned stage)
{
    printf("%u,%u,%" PRId64 ",%" PRIu64 ",%" PRId64 ",%u\n",
        r->id,stage,ptimer_test_time_ns,ptimer_get_count(r->timer),
        qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL),r->callbacks);
}
static void scenario(unsigned id, uint64_t count, uint64_t value,
                     bool frequency, unsigned policy, bool oneshot)
{
    Range r={.id=id};ptimer_test_time_ns=0;
    r.timer=ptimer_init(fired,&r,policy);
    ptimer_transaction_begin(r.timer);
    if(frequency) ptimer_set_freq(r.timer,value);
    else ptimer_set_period(r.timer,value);
    ptimer_set_limit(r.timer,count,1);ptimer_run(r.timer,oneshot);
    ptimer_transaction_commit(r.timer);
    int64_t edge=qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL);
    g_assert(edge>1);sample(&r,0);
    ptimer_test_time_ns=1;sample(&r,1);
    ptimer_test_time_ns=edge/2;sample(&r,2);
    ptimer_test_time_ns=edge-1;sample(&r,3);
    ptimer_test_time_ns=edge;sample(&r,4);
    QEMUTimer *timer=main_loop_tlg.tl[QEMU_CLOCK_VIRTUAL]->active_timers.next;
    g_assert(timer && timer->expire_time==edge);
    timer_del(timer);timer->cb(timer->opaque);sample(&r,5);
    ptimer_test_time_ns=edge+1;sample(&r,6);
    ptimer_transaction_begin(r.timer);ptimer_stop(r.timer);
    ptimer_transaction_commit(r.timer);sample(&r,7);ptimer_free(r.timer);
}
int main(void)
{
    static const uint64_t counts[]={3,7,65535,UINT32_MAX,UINT64_C(1)<<40,UINT64_C(1)<<52};
    static const uint64_t periods[]={1,7,1000000000,UINT64_C(1)<<40,INT64_MAX/16};
    static const uint32_t frequencies[]={3000000,168000000,UINT32_MAX};
    static const unsigned policies[]={0,1,16,17};
    setvbuf(stdout,NULL,_IONBF,0);qtest_allowed=true;
    for(unsigned i=0;i<QEMU_CLOCK_MAX;++i) main_loop_tlg.tl[i]=g_new0(QEMUTimerList,1);
    unsigned id=0;
    for(unsigned p=0;p<G_N_ELEMENTS(policies);++p) for(unsigned one=0;one<2;++one) {
        for(unsigned c=0;c<G_N_ELEMENTS(counts);++c) {
            for(unsigned n=0;n<G_N_ELEMENTS(periods);++n) {
                if((__uint128_t)(counts[c]+1)*periods[n]>INT64_MAX/2) continue;
                scenario(id++,counts[c],periods[n],false,policies[p],one);
            }
            for(unsigned n=0;n<G_N_ELEMENTS(frequencies);++n) {
                uint64_t fixed=(UINT64_C(1000000000)<<32)/frequencies[n];
                /* Keep the native reference's signed fractional multiplication
                 * representable; overflow behavior is not a portable oracle. */
                if((__uint128_t)(counts[c]+1)*(uint32_t)fixed>INT64_MAX) continue;
                if(((__uint128_t)counts[c]*fixed>>32)<2) continue;
                scenario(id++,counts[c],frequencies[n],true,policies[p],one);
            }
        }
    }
    printf("PTIMER_RANGE_DONE cases=%u\n",id);return 0;
}
