/* Independent quadrature table and TI slave-mode checks.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_timer.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){if(failures<16)fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
static void wr(LqStTimer *t,unsigned reg,unsigned value,uint64_t at){CHECK(lq_st_timer_write(t,reg,value,at));}
static void begin(LqStTimer *t,unsigned sms,unsigned ts,unsigned psc,unsigned filter,unsigned inverse,unsigned bits){
    CHECK(lq_st_timer_init(t,bits,0,1000000,1));CHECK(lq_st_timer_clock(t,0,1000000,1,true,false));
    wr(t,24,0x101|(filter<<4)|(filter<<12),0);wr(t,40,psc,0);wr(t,44,5,0);wr(t,20,1,0);wr(t,16,0,0);
    wr(t,32,(inverse&1?2u:0u)|(inverse&2?32u:0u),0);wr(t,8,sms|(ts<<4),0);wr(t,12,64,0);wr(t,0,1,0);
    CHECK(lq_st_timer_inputs(t,3,0,0));
}
int main(void){
    LqStTimer t;
    const int direction[16]={0,1,-1,0,-1,0,0,1,1,0,0,-1,0,-1,1,0};
    const unsigned phases[]={1,3,2,0,1,3,2,0,2,3,1,0};
    for(unsigned sms=1;sms<=3;++sms)for(unsigned filter=0;filter<16;++filter)for(unsigned inverse=0;inverse<4;++inverse)
    for(unsigned psc=0;psc<3;++psc)for(unsigned width=0;width<2;++width){
        begin(&t,sms,0,psc,filter,inverse,width?32:16);unsigned old=0,cnt=0,sub=0;uint64_t now=0;
        for(unsigned i=0;i<sizeof(phases)/sizeof(phases[0]);++i){
            const unsigned next=phases[i],changed=next^old;const int delta=direction[((old^inverse)<<2)|(next^inverse)];CHECK(delta!=0);
            unsigned flags=0;
            if(sms==3 || (sms==1 && changed==1) || (sms==2 && changed==2)){
                if(++sub>psc){sub=0;if(delta>0){if(cnt==5){cnt=0;flags=1;}else ++cnt;}else if(cnt==0){cnt=5;flags=1;}else --cnt;}
            }
            CHECK(lq_st_timer_inputs(&t,3,(uint8_t)next,now+1));now+=2000000;
            CHECK(lq_st_timer_advance(&t,now));CHECK(t.cnt==cnt && t.psc_count==sub && ((t.cr1&16)!=0)==(delta<0));
            CHECK((t.sr&65)==flags && t.encoder_ambiguous==0);wr(&t,16,0,now);old=next;
        }
        const unsigned before=t.cnt;CHECK(lq_st_timer_advance(&t,now+UINT64_C(1000000000)) && t.cnt==before);
    }
    /* ICPSC and CCxE apply to capture, not the encoder clock. */
    begin(&t,3,0,0,0,0,32);wr(&t,24,0x0d0d,0);
    for(unsigned i=0;i<4;++i){CHECK(lq_st_timer_inputs(&t,3,(uint8_t)phases[i],i*2000+1));CHECK(lq_st_timer_advance(&t,i*2000+1000));CHECK(t.cnt==i+1);}
    begin(&t,3,0,0,0,0,32);wr(&t,32,0x11,0);CHECK(lq_st_timer_inputs(&t,3,1,1));CHECK(lq_st_timer_advance(&t,1000));CHECK(t.ccr[0]==1);
    CHECK(lq_st_timer_inputs(&t,3,3,1001));CHECK(lq_st_timer_advance(&t,2000));CHECK(t.ccr[1]==2);
    /* Reject invented serial order for a sampled two-bit transition. */
    begin(&t,3,0,0,0,0,32);CHECK(lq_st_timer_inputs(&t,3,3,1));CHECK(lq_st_timer_advance(&t,1000));CHECK(t.cnt==0 && !(t.cr1&16) && t.encoder_ambiguous==1);
    CHECK(lq_st_timer_inputs(&t,3,2,1001));CHECK(lq_st_timer_advance(&t,2000));CHECK(t.cnt==1);
    /* Reset captures the pre-reset period; URS suppresses UIF, not TIF. */
    for(unsigned urs=0;urs<2;++urs){begin(&t,4,5,0,0,0,32);wr(&t,44,1000,0);wr(&t,32,1,0);wr(&t,0,1|(urs?4:0),0);
        CHECK(lq_st_timer_inputs(&t,3,1,4001));CHECK(lq_st_timer_advance(&t,5000));CHECK(t.cnt==0 && t.ccr[0]==5 && (t.sr&65)==(urs?64u:65u));CHECK(lq_st_timer_irq(&t));}
    /* Gate closes after counting the sampling clock edge; source phase and
     * prescaler residue survive the pause. TI2 polarity can invert its level. */
    for(unsigned ts=5;ts<=6;++ts){const unsigned bit=ts==5?1:2;
        begin(&t,5,ts,1,0,0,32);CHECK(lq_st_timer_advance(&t,4000) && !t.cnt);
        CHECK(lq_st_timer_inputs(&t,3,(uint8_t)bit,4001));CHECK(lq_st_timer_advance(&t,5000) && !t.cnt && (t.sr&64));
        CHECK(lq_st_timer_inputs(&t,3,0,8001));CHECK(lq_st_timer_advance(&t,9000) && t.cnt==2);
        CHECK(lq_st_timer_advance(&t,12000) && t.cnt==2);uint64_t due=0;CHECK(lq_st_timer_deadline(&t,&due) && due==UINT64_MAX);
    }
    for(unsigned ts=5;ts<=6;++ts){const unsigned bit=ts==5?1:2;
        begin(&t,5,ts,1,0,bit,32);CHECK(lq_st_timer_advance(&t,4000) && t.cnt==2);
        CHECK(lq_st_timer_inputs(&t,3,(uint8_t)bit,4001));CHECK(lq_st_timer_advance(&t,5000) && t.cnt==2 && t.psc_count==1);
        CHECK(lq_st_timer_advance(&t,8000) && t.cnt==2 && t.psc_count==1);
        CHECK(lq_st_timer_inputs(&t,3,0,8001));CHECK(lq_st_timer_advance(&t,12000) && t.cnt==4 && !t.psc_count);
    }
    /* Trigger starts without reset and can rearm a one-pulse timer. */
    begin(&t,6,5,0,0,0,32);wr(&t,0,8,0);wr(&t,36,2,0);CHECK(lq_st_timer_inputs(&t,3,1,1));
    CHECK(lq_st_timer_advance(&t,1000) && t.cnt==2 && (t.cr1&1));CHECK(lq_st_timer_advance(&t,5000) && t.cnt==0 && !(t.cr1&1) && (t.sr&65)==65);
    CHECK(lq_st_timer_inputs(&t,3,0,5001));CHECK(lq_st_timer_advance(&t,6000));CHECK(lq_st_timer_inputs(&t,3,1,6001));CHECK(lq_st_timer_advance(&t,7000) && (t.cr1&1) && t.cnt==0);
    /* External pulses go through PSC, not ICPSC; no silent CK_INT counts. */
    for(unsigned ts=4;ts<=6;++ts)for(unsigned polarity=0;polarity<3;++polarity)for(unsigned psc=0;psc<4;++psc){
        const unsigned pin=ts==6?2:1,shift=ts==6?4:0;begin(&t,7,ts,psc,0,0,32);
        wr(&t,24,0x0d0d,0);wr(&t,32,(polarity==0?0u:polarity==1?2u:10u)<<shift,0);
        unsigned pulses=0;uint64_t now=0;
        for(unsigned edge=0;edge<12;++edge){const bool high=(edge&1)==0;
            if(ts==4 || polarity==2 || high==(polarity==0))++pulses;
            CHECK(lq_st_timer_inputs(&t,3,high?(uint8_t)pin:0,now+1));now+=2000;
            CHECK(lq_st_timer_advance(&t,now));CHECK(t.cnt==(pulses/(psc+1))%6 && t.psc_count==pulses%(psc+1));}
        const unsigned count=t.cnt;CHECK(lq_st_timer_advance(&t,now+UINT64_C(1000000000)) && t.cnt==count);
    }
    /* Unsupported ETR/ITR/MSM and reserved combinations are transactional. */
    begin(&t,0,0,0,0,0,32);const unsigned bad[]={4,0x45,0x74,0x80,0x4000};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);++i){const LqStTimer before=t;CHECK(!lq_st_timer_write(&t,8,bad[i],0));CHECK(memcmp(&t,&before,sizeof(t))==0);}
    wr(&t,8,3,0);const LqStTimer before=t;CHECK(!lq_st_timer_write(&t,32,10,0));CHECK(memcmp(&t,&before,sizeof(t))==0);
    wr(&t,0,0,0);wr(&t,20,64,0);CHECK(!(t.cr1&1) && (t.sr&64) && lq_st_timer_irq(&t));wr(&t,16,~64u,0);CHECK(!lq_st_timer_irq(&t));
    wr(&t,8,0x54,0);const LqStTimer activeTrigger=t;CHECK(!lq_st_timer_write(&t,8,0x64,0));CHECK(memcmp(&t,&activeTrigger,sizeof(t))==0);
    wr(&t,8,0,0);wr(&t,8,0x64,0);CHECK(t.smcr==0x64);
    printf("STM32 slave: checks=%u failures=%u encoder=3 filters=16 polarity=4 ti=2 reset=1 gated=1 trigger=1 external=1 opm=rearm simultaneous=unordered\n",checks,failures);
    return failures?1:0;
}
