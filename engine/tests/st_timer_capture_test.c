/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_timer.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
static void wr(LqStTimer *t,uint32_t at,uint32_t value,uint64_t now){CHECK(lq_st_timer_write(t,at,value,now));}
static void input(LqStTimer *t,unsigned valid,unsigned levels,uint64_t at){CHECK(lq_st_timer_inputs(t,(uint8_t)valid,(uint8_t)levels,at));}
static void begin(LqStTimer *t,unsigned ch,unsigned select,unsigned filter,unsigned prescale,unsigned polarity,unsigned ckd){
    CHECK(lq_st_timer_init(t,ch&1?16:32,0,1000000,1));CHECK(lq_st_timer_clock(t,0,1000000,1,true,false));
    wr(t,0,ckd<<8,0);wr(t,44,65535,0);wr(t,20,1,0);wr(t,16,0,0);
    wr(t,24+4*(ch/2),(select|(prescale<<2)|(filter<<4))<<(8*(ch%2)),0);
    wr(t,32,(1u|(polarity&1?2u:0u)|(polarity&2?8u:0u))<<(4*ch),0);
    wr(t,12,2u<<ch,0);wr(t,0,1|(ckd<<8),0);input(t,15,0,0);
}
int main(void){
    LqStTimer t;uint64_t deadline=0;uint32_t value=0;
    begin(&t,0,1,0,0,0,0);input(&t,15,1,1);
    CHECK(lq_st_timer_deadline(&t,&deadline) && deadline==1000);
    CHECK(lq_st_timer_advance(&t,1000) && t.ccr[0]==1 && t.capture_at_ns[0]==1000 && (t.sr&2));
    wr(&t,52,999,1000);CHECK(t.ccr[0]==1); // read-only capture register
    CHECK(lq_st_timer_read(&t,52,1000,&value) && value==1 && !(t.sr&2));
    input(&t,15,0,1001);CHECK(lq_st_timer_advance(&t,2000));input(&t,15,1,2001);
    CHECK(lq_st_timer_advance(&t,3000) && t.ccr[0]==3 && !(t.sr&512));
    input(&t,15,0,3001);CHECK(lq_st_timer_advance(&t,4000));input(&t,15,1,4001);
    CHECK(lq_st_timer_advance(&t,5000) && t.ccr[0]==5 && (t.sr&512));
    CHECK(lq_st_timer_read(&t,52,5000,&value) && value==5 && !(t.sr&2) && (t.sr&512));
    wr(&t,16,~512u,5000);CHECK(!(t.sr&512));
    /* A pulse entirely between sampler edges does not qualify, even ICF=0. */
    begin(&t,0,1,0,0,0,0);input(&t,15,1,1);input(&t,15,0,500);CHECK(lq_st_timer_advance(&t,2000) && !(t.sr&2));
    /* Every filter encoding/CKD: qualifying N consecutive samples, with all
     * four channels and paired TI selection. No per-input-clock event loop. */
    const unsigned divs[]={1,1,1,1,2,2,4,4,8,8,16,16,16,32,32,32};
    const unsigned lengths[]={1,2,4,8,6,8,6,8,6,8,5,6,8,5,6,8};
    for(unsigned ch=0;ch<4;++ch)for(unsigned sel=1;sel<=2;++sel)for(unsigned filter=0;filter<16;++filter)for(unsigned ckd=0;ckd<3;++ckd){
        begin(&t,ch,sel,filter,0,0,ckd);const unsigned pin=sel==1?ch:(ch^1);
        const unsigned div=divs[filter]*((filter>=1 && filter<=3)?1u:1u<<ckd);
        const uint64_t at=(uint64_t)div*lengths[filter]*1000;
        input(&t,15,1u<<pin,1);CHECK(lq_st_timer_deadline(&t,&deadline) && deadline==at);
        CHECK(lq_st_timer_advance(&t,at-1) && !(t.sr&(2u<<ch)));
        CHECK(lq_st_timer_advance(&t,at) && t.ccr[ch]==(uint32_t)(at/1000) && t.capture_at_ns[ch]==at && (t.sr&(2u<<ch)));
        CHECK(lq_st_timer_irq(&t) && !lq_st_timer_output(&t,ch).enabled);
    }
    /* Prescalers count selected edges, including both-edge mode. */
    for(unsigned div=0;div<4;++div){
        begin(&t,0,1,0,div,0,0);
        for(unsigned rise=1;rise<=(1u<<div);++rise){
            const uint64_t high=(rise*2-2)*1000+1,low=high+1000;
            input(&t,15,1,high);CHECK(lq_st_timer_advance(&t,high+999));
            CHECK(((t.sr&2)!=0)==(rise==(1u<<div)));
            input(&t,15,0,low);CHECK(lq_st_timer_advance(&t,low+999));
        }
    }
    begin(&t,1,1,0,0,3,0);input(&t,15,2,1);CHECK(lq_st_timer_advance(&t,1000));input(&t,15,0,1001);
    CHECK(lq_st_timer_advance(&t,2000) && t.ccr[1]==2 && (t.sr&1024));
    begin(&t,0,1,0,0,1,0);input(&t,15,1,1);CHECK(lq_st_timer_advance(&t,1000) && !(t.sr&2));input(&t,15,0,1001);
    CHECK(lq_st_timer_advance(&t,2000) && t.ccr[0]==2 && (t.sr&2));
    /* Rejected glitches restart qualification. Retiming retains partial
     * qualification and source phase, while counter PSC remains independent. */
    begin(&t,0,1,3,0,0,0);input(&t,15,1,1);input(&t,15,0,3001);input(&t,15,1,4001);
    CHECK(lq_st_timer_deadline(&t,&deadline) && deadline==12000);
    CHECK(lq_st_timer_clock(&t,6500,2000000,1,true,false));
    CHECK(lq_st_timer_deadline(&t,&deadline) && deadline==9250);
    CHECK(lq_st_timer_advance(&t,9250) && t.ccr[0]==12 && t.capture_at_ns[0]==9250);
    /* Capture still operates with CEN=0; CCxG bypasses input filtering/PSC. */
    begin(&t,0,1,15,3,0,0);wr(&t,0,0,0);wr(&t,20,2,1);
    CHECK(t.ccr[0]==0 && (t.sr&2));wr(&t,20,2,2);CHECK(t.sr&512);
    /* CCxS write protection while enabled and prescaler reset while disabled. */
    wr(&t,24,0,2);CHECK((t.ccmr[0]&3)==1);
    wr(&t,32,0,2);wr(&t,24,0,2);CHECK(t.ccmr[0]==0);
    const LqStTimer before=t;
    CHECK(!lq_st_timer_write(&t,24,3,3) && !memcmp(&t,&before,sizeof(t)));
    CHECK(!lq_st_timer_write(&t,32,9,3) && !memcmp(&t,&before,sizeof(t)));
    CHECK(!lq_st_timer_inputs(&t,16,0,3) && !memcmp(&t,&before,sizeof(t)));
    printf("STM32 timer capture: checks=%u failures=%u channels=4 selectors=2 filters=16 ckd=3 prescalers=4 polarity=3 overcapture=1 ccr=read-clear retime=phase-preserved\n",checks,failures);
    return failures!=0;
}
