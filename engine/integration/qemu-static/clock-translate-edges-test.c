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
        CHECK(fegetround()==modes[i]);
    }
    CHECK(fesetround(original)==0);
    printf("TCG clock translate edges: checks=%u rounding_modes=4 future_modes=2 carry_limit=1\n",checks);
    return 0;
}
