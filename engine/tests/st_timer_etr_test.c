/* ETR prescaler-before-filter, clock selection and OCREF clear checks.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_timer.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){if(failures<16)fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
static void wr(LqStTimer *t,unsigned reg,unsigned value,uint64_t at){CHECK(lq_st_timer_write(t,reg,value,at));}
static void begin(LqStTimer *t,unsigned smcr,unsigned ckd,unsigned psc,unsigned bits){
    CHECK(lq_st_timer_init(t,bits,0,1000000,1));CHECK(lq_st_timer_clock(t,0,1000000,1,true,false));
    wr(t,0,ckd<<8,0);wr(t,40,psc,0);wr(t,44,9,0);wr(t,20,1,0);wr(t,16,0,0);wr(t,8,smcr,0);wr(t,0,(ckd<<8)|1,0);
    CHECK(lq_st_timer_inputs(t,31,0,0));
}
int main(void){
    LqStTimer t;uint64_t due;
    const unsigned lengths[]={1,2,4,8,6,8,6,8,6,8,5,6,8,5,6,8},divs[]={1,1,1,1,2,2,4,4,8,8,16,16,16,32,32,32};
    /* Independent binary-divider phase convention: phase zero at binding,
     * MSB is ETRP, input-active edges clock ETPS before any ETF sampling.
     * Its initial phase remains a nominal, not silicon-validated convention. */
    for(unsigned etps=0;etps<4;++etps)for(unsigned filter=0;filter<16;++filter)for(unsigned ckd=0;ckd<3;++ckd)
    for(unsigned inverse=0;inverse<2;++inverse)for(unsigned width=0;width<2;++width){
        begin(&t,0x4000|(etps<<12)|(filter<<8)|(inverse<<15),ckd,3,width?32:16);
        CHECK(lq_st_timer_uses_etr(&t));unsigned phase=0,pulses=0;bool previous=etps?false:inverse!=0;uint64_t now=0;
        const unsigned divider=1u<<etps,sample=divs[filter]*((filter>=1 && filter<=3)?1u:1u<<ckd);
        for(unsigned edge=0;edge<32;++edge){
            const bool raw=(edge&1)==0,active=raw^(inverse!=0);bool next;
            if(!etps)next=active;
            else {if(active)phase=(phase+1)%divider;next=phase>=divider/2;}
            if(next && !previous)++pulses;
            CHECK(lq_st_timer_inputs(&t,31,raw?16:0,now+1));CHECK(lq_st_timer_deadline(&t,&due));
            if(next!=previous){const uint64_t first=((now/1000)/sample+1)*sample;CHECK(due==(first+(uint64_t)(lengths[filter]-1)*sample)*1000);}
            else CHECK(due==UINT64_MAX);
            now+=2000000;CHECK(lq_st_timer_advance(&t,now));
            CHECK(t.cnt==(pulses/4)%10 && t.psc_count==pulses%4 && t.filter_level[4]==next && !(t.sr&64));previous=next;
        }
        const unsigned old=t.cnt;CHECK(lq_st_timer_advance(&t,now+UINT64_C(1000000000)) && t.cnt==old);
    }
    /* A narrow raw pulse is rejected at /1 but clocks the asynchronous /2
     * prescaler. Filtering the raw pin before ETPS would miss this change. */
    for(unsigned etps=0;etps<2;++etps){begin(&t,0x4000|(etps<<12),0,0,32);
        CHECK(lq_st_timer_inputs(&t,31,16,1));CHECK(lq_st_timer_inputs(&t,31,0,10));CHECK(lq_st_timer_advance(&t,1000));CHECK(t.cnt==etps);}
    /* ETR as TRGI and ECE together must clock once, not twice. */
    begin(&t,0x4077,0,0,32);CHECK(lq_st_timer_inputs(&t,31,16,1));CHECK(lq_st_timer_advance(&t,1000) && t.cnt==1 && (t.sr&64));
    begin(&t,0x4067,0,0,32);wr(&t,24,0x100,0);CHECK(lq_st_timer_inputs(&t,31,16,1));CHECK(lq_st_timer_advance(&t,1000) && t.cnt==1 && !(t.sr&64));
    CHECK(lq_st_timer_inputs(&t,31,18,1001));CHECK(lq_st_timer_advance(&t,2000) && t.cnt==1 && (t.sr&64));
    /* TI2 gate and trigger control a separate ETR clock. Simultaneous
     * qualified edges apply the control before the external count pulse. */
    for(unsigned sms=4;sms<=6;++sms){begin(&t,0x4060|sms,0,0,32);wr(&t,24,0x100,0);
        if(sms==4){wr(&t,36,2,0);wr(&t,32,0x10,0);}
        if(sms==6)wr(&t,0,0,0);
        CHECK(lq_st_timer_inputs(&t,31,18,1));CHECK(lq_st_timer_advance(&t,1000) && t.cnt==1 && (t.sr&64));
        if(sms==4)CHECK(t.ccr[1]==2);
        CHECK(lq_st_timer_inputs(&t,31,0,1001));CHECK(lq_st_timer_advance(&t,2000));
        CHECK(lq_st_timer_inputs(&t,31,16,2001));CHECK(lq_st_timer_advance(&t,3000) && t.cnt==(sms==5?1u:2u));
    }
    /* OCREF clear stays latched after ETR falls, until an enabled UEV.
     * Forced OC modes ignore the clear request. Both PWM polarities clear. */
    for(unsigned mode=0;mode<8;++mode)for(unsigned ch=0;ch<4;++ch){
        begin(&t,0,0,0,ch&1?16:32);wr(&t,44,7,0);wr(&t,24+4*(ch/2),(0x80|(mode<<4))<<(8*(ch%2)),0);
        wr(&t,52+4*ch,5,0);wr(&t,32,1u<<(4*ch),0);wr(&t,20,1,0);wr(&t,16,0,0);
        CHECK(lq_st_timer_uses_etr(&t));CHECK(lq_st_timer_inputs(&t,31,16,1001));CHECK(lq_st_timer_advance(&t,2000));
        CHECK(t.oc_ref[ch]==(mode==5));if(mode!=4 && mode!=5)CHECK(t.oc_cleared[ch]);
        CHECK(lq_st_timer_inputs(&t,31,0,2001));CHECK(lq_st_timer_advance(&t,7000));CHECK(t.oc_ref[ch]==(mode==5));
        CHECK(lq_st_timer_advance(&t,8000) && !t.oc_cleared[ch]);
        if(mode==6 || mode==7)CHECK(t.oc_ref[ch]==(mode==6));
    }
    begin(&t,0,0,0,32);wr(&t,44,7,0);wr(&t,24,0xe0,0);wr(&t,52,5,0);wr(&t,20,1,0);
    CHECK(lq_st_timer_inputs(&t,31,16,1001));CHECK(lq_st_timer_advance(&t,8000) && !t.oc_ref[0] && t.oc_cleared[0]);
    CHECK(lq_st_timer_inputs(&t,31,0,8001));wr(&t,0,3,9000);CHECK(lq_st_timer_advance(&t,20000) && !t.oc_ref[0] && t.oc_cleared[0]);
    wr(&t,0,1,20000);CHECK(lq_st_timer_advance(&t,24000) && t.oc_ref[0] && !t.oc_cleared[0]);
    /* Folding silent periods must release a low-input clear latch at the
     * same update as finely observed execution, including OC toggle parity. */
    for(unsigned center=0;center<2;++center)for(unsigned mode=0;mode<8;++mode){
        begin(&t,0,0,0,32);wr(&t,44,7,0);wr(&t,24,0x80|(mode<<4),0);wr(&t,52,5,0);
        if(center){wr(&t,0,0,0);wr(&t,0,0x60,0);wr(&t,20,1,0);wr(&t,0,0x61,0);}
        else wr(&t,20,1,0);
        CHECK(lq_st_timer_inputs(&t,31,16,1001));CHECK(lq_st_timer_advance(&t,2000));
        CHECK(lq_st_timer_inputs(&t,31,0,2001));CHECK(lq_st_timer_advance(&t,3000));LqStTimer fine=t;
        for(unsigned ns=4000;ns<=1003000;ns+=1000)CHECK(lq_st_timer_advance(&fine,ns));
        CHECK(lq_st_timer_advance(&t,1003000));CHECK(!memcmp(&t,&fine,sizeof(t)));
    }
    /* Partial sampler phase survives an input-frequency change. */
    begin(&t,0x4300,0,0,32);CHECK(lq_st_timer_inputs(&t,31,16,1));CHECK(lq_st_timer_clock(&t,3500,2000000,1,true,false));
    CHECK(lq_st_timer_deadline(&t,&due) && due==5750);CHECK(lq_st_timer_advance(&t,5750) && t.cnt==1);
    /* Clear cannot use prescaled ETR or ECE; encoder cannot use ECE. */
    begin(&t,0,0,0,32);wr(&t,24,0x80,0);const LqStTimer clear=t;
    CHECK(!lq_st_timer_write(&t,8,0x4000,0) && !memcmp(&t,&clear,sizeof(t)));CHECK(!lq_st_timer_write(&t,8,0x1000,0));
    begin(&t,0x4000,0,0,32);const LqStTimer external=t;CHECK(!lq_st_timer_write(&t,24,0x80,0) && !memcmp(&t,&external,sizeof(t)));
    CHECK(!lq_st_timer_write(&t,8,0x4003,0));CHECK(!lq_st_timer_write(&t,8,0x4074,0));
    printf("STM32 ETR: checks=%u failures=%u etps=4 etf=16 ckd=3 polarity=2 divider=before-filter clear=latched mixed-ti=3 phase=nominal\n",checks,failures);
    return failures?1:0;
}
