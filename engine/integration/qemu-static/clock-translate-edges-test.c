/* Additional pure-clock boundaries under all standard host rounding modes.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include <fenv.h>
#include "clock_restore.h"
static unsigned checks;
#define CHECK(x) do {if(!(x)){printf("clock edge check %d: %s\n",__LINE__,#x);return 1;}++checks;}while(0)
static LqTcgClockSample legacy(double own,double global)
{
    return (LqTcgClockSample){.mode=LQ_TCG_CLOCK_LEGACY,.legacy_own_ns=own,
        .legacy_global_ns=global,.legacy_period_ps=62500,.reported_global_ns=(int64_t)global};
}
static int check_pair(LqTcgClockSample saved,LqTcgClockSample current,int expected,uint64_t own_bits)
{
    LqTcgClockSample out,before;memset(&out,0xa5,sizeof(out));memcpy(&before,&out,sizeof(out));
    CHECK(lq_tcg_clock_translate(&saved,&current,&out)==expected);
    if(expected) CHECK(!memcmp(&out,&before,sizeof(out)));
    else {uint64_t bits;memcpy(&bits,&out.legacy_own_ns,8);CHECK(bits==own_bits);}
    return 0;
}
static int deadline_pair(LqTcgClockSample saved,LqTcgClockSample current,int64_t expiry,
                         int expected,int64_t edge,bool due,bool exact)
{
    LqTcgClockDeadline out,before;memset(&out,0xa5,sizeof(out));memcpy(&before,&out,sizeof(out));
    CHECK(lq_tcg_clock_deadline(&saved,&current,expiry,&out)==expected);
    if(expected) CHECK(!memcmp(&out,&before,sizeof(out)));
    else CHECK(out.edge_ps==edge && out.due==due && out.exact_ns_origin==exact);
    return 0;
}
static LqTcgClockSample rational(int64_t ps,uint64_t phase,uint64_t den)
{
    return (LqTcgClockSample){.mode=LQ_TCG_CLOCK_RATIONAL,.reported_global_ns=ps/1000,
        .own={.now_ps=ps,.phase=phase,.hz=den,.period_num=den},
        .global={.now_ps=ps,.phase=phase,.hz=den,.period_num=den}};
}
int main(void)
{
    int original=fegetround();
    static const int modes[]={FE_TONEAREST,FE_DOWNWARD,FE_UPWARD,FE_TOWARDZERO};
    for(unsigned i=0;i<G_N_ELEMENTS(modes);++i) {
        CHECK(fesetround(modes[i])==0);
        CHECK(check_pair(legacy(0x1p-1074,0x1p62),legacy(0x1p62,0x1p62),0,1)==0);
        CHECK(check_pair(legacy(0x1p-53,0),legacy(1,1),0,UINT64_C(0x3ff0000000000000))==0);
        CHECK(check_pair(legacy(0x1.8p-52,0),legacy(1,1),0,UINT64_C(0x3ff0000000000002))==0);
        CHECK(check_pair(legacy(0x1p-54,0),legacy(0x1.fffffffffffffp-1,0x1.fffffffffffffp-1),0,UINT64_C(0x3ff0000000000000))==0);
        CHECK(check_pair(legacy(512,0),legacy(0x1.fffffffffffffp62,0x1.fffffffffffffp62),-ERANGE,0)==0);
        CHECK(check_pair(legacy(0,1),legacy(0,0),-ERANGE,0)==0); /* valid future record */
        LqTcgClockSample saved={.mode=LQ_TCG_CLOCK_RATIONAL,.reported_global_ns=1,
            .own={.hz=1,.period_num=62500},.global={.now_ps=1000,.hz=1,.period_num=62500}};
        LqTcgClockSample current=saved;current.reported_global_ns=0;current.global.now_ps=0;
        CHECK(check_pair(saved,current,-ERANGE,0)==0);
        CHECK(check_pair(legacy(0,0),current,-EXDEV,0)==0);
        CHECK(deadline_pair(legacy(125.25,125.25),legacy(187.75,187.75),188,0,250500,false,false)==0);
        CHECK(deadline_pair(legacy(125.25,125.25),legacy(187.75,187.75),125,0,187750,true,false)==0);
        CHECK(deadline_pair(legacy(0,0),legacy(0x1p-1074,0x1p-1074),1,0,1001,false,false)==0);
        CHECK(deadline_pair(legacy(125.25,125.25),legacy(125,125),126,-ERANGE,0,false,false)==0);
        CHECK(deadline_pair(legacy(0,0),legacy(0x1p54,0x1p54),1,-ERANGE,0,false,false)==0);
        CHECK(deadline_pair(rational(0,0,4),rational(125000,1,4),1,0,126001,false,false)==0);
        CHECK(deadline_pair(rational(0,0,4),rational(INT64_MAX-1,1,4),0,-ERANGE,0,false,false)==0);
        CHECK(deadline_pair(rational(0,0,1),rational(INT64_MAX-1000,0,1),1,-ERANGE,0,false,false)==0);
        CHECK(deadline_pair(rational(999,3,4),rational(INT64_MAX-500,0,4),1,0,INT64_MAX-499,false,false)==0);
        CHECK(fegetround()==modes[i]);
    }
    CHECK(fesetround(original)==0);
    printf("TCG clock translate edges: checks=%u rounding_modes=4 future_modes=2 carry_limit=1 deadline_cases=9\n",checks);
    return 0;
}
