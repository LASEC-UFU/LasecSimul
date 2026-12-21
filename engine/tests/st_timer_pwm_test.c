/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_timer.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
static void wr(LqStTimer *t,uint32_t at,uint32_t v,uint64_t now){CHECK(lq_st_timer_write(t,at,v,now));}
static void begin(LqStTimer *t,unsigned bits,unsigned channel,unsigned mode,uint32_t ccr,bool down,bool invert){
    CHECK(lq_st_timer_init(t,bits,0,1000000,1));CHECK(lq_st_timer_clock(t,0,1000000,1,true,false));
    wr(t,44,9,0);wr(t,0,down?16:0,0);wr(t,24+4*(channel/2),mode<<(4+8*(channel%2)),0);
    wr(t,52+4*channel,ccr,0);wr(t,32,(1u|(invert?2u:0u))<<(4*channel),0);wr(t,20,1,0);wr(t,16,0,0);
    wr(t,0,1|(down?16:0),0);
}
int main(void){
    LqStTimer t;
    for(unsigned bits=16;bits<=32;bits+=16)for(unsigned channel=0;channel<4;++channel)
    for(unsigned down=0;down<2;++down)for(unsigned mode=6;mode<=7;++mode)
    for(unsigned invert=0;invert<2;++invert)for(unsigned ccr=0;ccr<=11;++ccr){
        begin(&t,bits,channel,mode,ccr,down!=0,invert!=0);
        unsigned first=ccr>9?10:down?9-ccr:ccr;if(!first)first=10;
        for(unsigned tick=0;tick<=35;++tick){
            CHECK(lq_st_timer_advance(&t,tick*1000));const unsigned cnt=down?9-tick%10:tick%10;
            bool high=down?cnt<=ccr:cnt<ccr;if(mode==7)high=!high;if(invert)high=!high;
            const LqStTimerOutput out=lq_st_timer_output(&t,channel);
            CHECK(t.cnt==cnt && out.enabled && out.high==high);
            CHECK(((t.sr&(2u<<channel))!=0)==(tick>=first));
        }
    }
    /* CCR preload is visible to reads, but reaches the comparator at UEV. */
    begin(&t,32,0,6,3,false,false);wr(&t,24,0x68,0);wr(&t,52,7,2000);
    CHECK(t.ccr[0]==7 && t.active_ccr[0]==3);
    CHECK(lq_st_timer_advance(&t,3000) && !lq_st_timer_output(&t,0).high);
    CHECK(lq_st_timer_advance(&t,10000) && t.active_ccr[0]==7 && lq_st_timer_output(&t,0).high);
    CHECK(lq_st_timer_advance(&t,17000) && !lq_st_timer_output(&t,0).high);
    /* CCER can drive PWM before CEN; disabled channels retain their reference. */
    wr(&t,0,0,17000);wr(&t,36,0,17000);CHECK(lq_st_timer_output(&t,0).high);
    wr(&t,32,0,17000);CHECK(!lq_st_timer_output(&t,0).enabled);wr(&t,32,3,17000);
    CHECK(lq_st_timer_output(&t,0).enabled && !lq_st_timer_output(&t,0).high);
    /* Active/inactive/toggle/frozen compare modes and late materialization. */
    begin(&t,16,0,1,3,false,false);CHECK(!t.oc_ref[0]);CHECK(lq_st_timer_advance(&t,3000) && t.oc_ref[0]);
    wr(&t,24,0,3000);CHECK(lq_st_timer_advance(&t,1000000) && t.oc_ref[0]);
    wr(&t,24,0x20,1000000);CHECK(lq_st_timer_advance(&t,1003000) && !t.oc_ref[0]);
    begin(&t,16,0,3,3,false,false);CHECK(lq_st_timer_advance(&t,UINT64_C(1000000000000)) && !t.oc_ref[0] && (t.sr&2));
    wr(&t,24,0x50,UINT64_C(1000000000000));CHECK(lq_st_timer_output(&t,0).high);
    wr(&t,24,0x40,UINT64_C(1000000000000));CHECK(!lq_st_timer_output(&t,0).high);
    /* Compare IRQ does not depend on output enable; update is a conservative
     * wakeup when the next compare lies beyond the current period. */
    begin(&t,16,0,0,3,false,false);wr(&t,32,0,0);wr(&t,12,2,0);uint64_t at=0;
    CHECK(lq_st_timer_deadline(&t,&at) && at==3000);CHECK(lq_st_timer_advance(&t,3000) && lq_st_timer_irq(&t));
    wr(&t,16,~2u,3000);CHECK(!lq_st_timer_irq(&t) && lq_st_timer_deadline(&t,&at) && at==10000);
    CHECK(lq_st_timer_advance(&t,10000) && !lq_st_timer_irq(&t));CHECK(lq_st_timer_deadline(&t,&at) && at==13000);
    CHECK(lq_st_timer_advance(&t,13000) && lq_st_timer_irq(&t));
    wr(&t,16,0,13000);wr(&t,20,2,13000);CHECK(lq_st_timer_irq(&t));
    /* Every unsupported input/capture/clear/complementary configuration is
     * atomic, even if time would otherwise advance through a match. */
    const LqStTimer before=t;const uint32_t invalid[][2]={{24,3},{28,0x10000},{32,4},{20,32},{12,0x20}};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);++i){CHECK(!lq_st_timer_write(&t,invalid[i][0],invalid[i][1],14000));CHECK(!memcmp(&t,&before,sizeof(t)));}
    CHECK(!lq_st_timer_output(&t,4).enabled);
    printf("STM32 timer PWM: checks=%u failures=%u channels=4 widths=16,32 directions=2 modes=1,2,3,4,5,6,7 preload=1 compareIrq=1\n",checks,failures);
    return failures!=0;
}
