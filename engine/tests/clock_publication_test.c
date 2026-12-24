/* Source-extracted publication contract, with stubbed owner/clock storage.
 * Real native execution is a separate gate. SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/time.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct CPUState { struct CPUState *next; } CPUState;
typedef struct LqTcgClockSample {
    unsigned mode;
    LqClock own, global;
    double legacy_own_ns, legacy_global_ns;
} LqTcgClockSample;
#define LQ_TCG_CLOCK_RATIONAL 1u
#define CPU_NEXT(cpu) ((cpu)->next)
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"%d: %s\n",__LINE__,#x); exit(1); } } while (0)
static CPUState cpu0, cpu1, *first_cpu;
static struct { unsigned vm_clock_seqlock, vm_clock_lock; } timers_state;
static LqClock lq_global_clock;
static double icount_global_ns;
static LqTcgClockSample fixture;
static int capture_status;
static unsigned captures, writes, depth;
static int lq_tcg_clock_capture(CPUState *cpu, LqTcgClockSample *sample) {
    ++captures;
    if (!cpu) return -EINVAL;
    if (capture_status) return capture_status;
    *sample=fixture; return 0;
}
static void seqlock_write_lock(unsigned *sequence, unsigned *lock) {
    CHECK(sequence==&timers_state.vm_clock_seqlock && lock==&timers_state.vm_clock_lock && !depth);
    ++depth; ++writes;
}
static void seqlock_write_unlock(unsigned *sequence, unsigned *lock) {
    CHECK(sequence==&timers_state.vm_clock_seqlock && lock==&timers_state.vm_clock_lock && depth==1);
    --depth;
}
static void lq_clock_store(LqClock *storage, const LqClock *value) { *storage=*value; }
static double lq_clock_projection(const LqClock *clock) {
    return (double)clock->now_ps/1000.0+(double)clock->phase/((double)clock->hz*1000.0);
}
#include "publication-bodies.inc"

typedef struct Observation {
    LqClock global;
    double ns;
    int status;
    unsigned captures, writes;
} Observation;
static Observation observe(int (*publish)(CPUState *), unsigned topology) {
    first_cpu=topology==1?&cpu1:&cpu0; cpu0.next=topology==2?&cpu1:NULL;
    lq_global_clock=fixture.global;
    icount_global_ns=fixture.mode==LQ_TCG_CLOCK_RATIONAL?lq_clock_projection(&fixture.global):fixture.legacy_global_ns;
    captures=writes=depth=0;
    int status=publish(topology==3?NULL:&cpu0);
    CHECK(!depth);
    Observation result={lq_global_clock,icount_global_ns,status,captures,writes}; return result;
}
static unsigned long long cases;
static void check_case(unsigned topology) {
    Observation before=observe(publish_reference,topology), after=observe(publish_candidate,topology);
    CHECK(before.status==after.status && before.ns==after.ns);
    CHECK(!memcmp(&before.global,&after.global,sizeof(LqClock)));
    CHECK(before.captures==1 && after.captures==1);
    const bool accepted=!capture_status && topology==0;
    const bool ahead=fixture.mode==LQ_TCG_CLOCK_RATIONAL?
        lq_clock_compare(&fixture.own,&fixture.global)>0:fixture.legacy_own_ns>fixture.legacy_global_ns;
    CHECK(before.writes==(unsigned)accepted && after.writes==(unsigned)(accepted && ahead));
    ++cases;
}
int main(void) {
    const uint64_t rates[][2]={{1000000000000ULL,16000000},{1000000000000ULL,12000000},
        {10,3},{20,6},{1000000000000000ULL,999999999999999ULL}};
    const LqTime times[]={0,1,137,LQ_TIME_NEVER-2,LQ_TIME_NEVER-1};
    const int errors[]={0,-EINVAL,-EPERM,-EBUSY,-ENOTSUP};
    for (unsigned mode=0;mode<2;++mode)
    for (unsigned a=0;a<5;++a) for (unsigned b=0;b<5;++b)
    for (unsigned t=0;t<5;++t) for (unsigned u=0;u<5;++u)
    for (unsigned pa=0;pa<3;++pa) for (unsigned pb=0;pb<3;++pb) {
        fixture.mode=mode;
        CHECK(lq_clock_init_ratio(&fixture.own,times[t],rates[a][0],rates[a][1]));
        CHECK(lq_clock_init_ratio(&fixture.global,times[u],rates[b][0],rates[b][1]));
        fixture.own.phase=pa==0?0:pa==1?fixture.own.hz/2:fixture.own.hz-1;
        fixture.global.phase=pb==0?0:pb==1?fixture.global.hz/2:fixture.global.hz-1;
        fixture.legacy_own_ns=(double)times[t]/1000.0+pa*0.125;
        fixture.legacy_global_ns=(double)times[u]/1000.0+pb*0.125;
        for (unsigned e=0;e<5;++e) for (unsigned topology=0;topology<4;++topology) {
            capture_status=errors[e]; check_case(topology);
        }
    }
    CHECK(cases==225000);
    printf("ClockPublication cases=%llu capture=1 state=exact noopWrites=0\n",cases);
    return 0;
}
