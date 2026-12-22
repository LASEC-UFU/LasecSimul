/* Chronological TRGO/ITR tests; no native CPU or Core dependency.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_timer_link.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){if(failures<16)fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
static void wr(LqStTimerLink *g,unsigned slot,unsigned reg,unsigned value,uint64_t at){CHECK(lq_st_timer_link_write(g,slot,reg,value,at));}
static void setup(LqStTimerLink *g,unsigned mms,unsigned sms,uint64_t origin){
    const unsigned bits[]={32,16};CHECK(lq_st_timer_link_init(g,2,bits,origin,1000000,1));
    CHECK(lq_st_timer_link_route(g,0,1,1));CHECK(lq_st_timer_link_route(g,1,0,2));CHECK(lq_st_timer_link_clock(g,origin,1000000,1,3,0));
    wr(g,0,4,mms<<4,origin);wr(g,0,44,3,origin);wr(g,0,52,1,origin);wr(g,0,56,2,origin);wr(g,0,60,2,origin);wr(g,0,64,2,origin);
    wr(g,0,24,0x6060,origin);wr(g,0,28,0x6060,origin);wr(g,0,20,1,origin);wr(g,0,16,0,origin);
    wr(g,1,44,5,origin);wr(g,1,20,1,origin);wr(g,1,16,0,origin);wr(g,1,8,0x10|sms,origin);wr(g,1,0,sms==6?0:1,origin);wr(g,0,0,1,origin);
}
static void trc_capture(void){
    for(unsigned bits=16;bits<=32;bits+=16)for(unsigned c=0;c<4;++c)for(unsigned psc=0;psc<4;++psc)
    for(unsigned filter=0;filter<16;++filter)for(unsigned polarity=0;polarity<3;++polarity){
        LqStTimer t;CHECK(lq_st_timer_init(&t,bits,1234,1000000,1));CHECK(lq_st_timer_clock(&t,1234,1000000,1,true,false));
        CHECK(lq_st_timer_itr(&t,2,0,0,1234));CHECK(lq_st_timer_write(&t,8,0x10,1234));
        CHECK(lq_st_timer_write(&t,24+(c/2)*4,(3u|(psc<<2)|(filter<<4))<<(8*(c%2)),1234));
        CHECK(lq_st_timer_write(&t,32,(polarity==0?1u:polarity==1?3u:11u)<<(4*c),1234));
        CHECK(lq_st_timer_write(&t,12,2u<<c,1234));CHECK(lq_st_timer_write(&t,0,1,1234));
        const unsigned div=1u<<psc;
        for(unsigned n=1;n<=div*2;++n){
            const uint64_t at=1234+n*1000;
            // Noise on pads and all ICxF/polarity settings must not transform TRC.
            CHECK(lq_st_timer_inputs(&t,15,(n&1)?15:0,at));
            CHECK(lq_st_timer_itr(&t,2,2,2,at));
            CHECK(t.ccr[c]==(n/div)*div && t.capture_div[c]==n%div);
            CHECK(((t.sr&(2u<<c))!=0)==(n>=div));
            CHECK(((t.sr&(512u<<c))!=0)==(n==div*2));
            CHECK(lq_st_timer_irq(&t)==(n>=div));CHECK(!lq_st_timer_output(&t,c).enabled);
            if(n&1)CHECK(lq_st_timer_itr(&t,2,0,0,at+1));
        }
        uint32_t value=0;const uint64_t at=1234+div*2000;
        CHECK(lq_st_timer_read(&t,52+4*c,at,&value) && value==div*2);
        CHECK(!(t.sr&(2u<<c)) && (t.sr&(512u<<c)) && !lq_st_timer_irq(&t));
        CHECK(lq_st_timer_write(&t,16,0,at) && !t.sr);
        const LqStTimer saved=t;
        CHECK(!lq_st_timer_write(&t,8,0x50,at) && !memcmp(&t,&saved,sizeof(t)));
        CHECK(!lq_st_timer_write(&t,8,0x20,at) && !memcmp(&t,&saved,sizeof(t)));
    }
    LqStTimer t;CHECK(lq_st_timer_init(&t,16,0,1000000,1));CHECK(lq_st_timer_clock(&t,0,1000000,1,true,false));
    CHECK(lq_st_timer_itr(&t,2,2,0,0));CHECK(lq_st_timer_write(&t,8,0x10,0));
    CHECK(lq_st_timer_write(&t,24,3,0));CHECK(lq_st_timer_write(&t,32,1,0));
    CHECK(lq_st_timer_itr(&t,2,2,0,1000) && !t.sr); // binding high is not an event
    CHECK(lq_st_timer_itr(&t,2,2,2,2000) && t.ccr[0]==0 && (t.sr&2)); // capture with CEN=0
    CHECK(lq_st_timer_clock(&t,2000,1000000,1,false,false));const LqStTimer stopped=t;
    CHECK(lq_st_timer_itr(&t,2,2,2,3000) && t.ccr[0]==stopped.ccr[0] && t.sr==stopped.sr);
    CHECK(lq_st_timer_clock(&t,3000,1000000,1,true,false));CHECK(lq_st_timer_write(&t,0,1,3000));
    CHECK(lq_st_timer_write(&t,8,0x14,3000));CHECK(lq_st_timer_itr(&t,2,2,2,13000));
    CHECK(t.ccr[0]==10 && t.cnt==0); // capture precedes slave reset
    CHECK(lq_st_timer_write(&t,8,0x17,13000));CHECK(lq_st_timer_itr(&t,2,2,2,14000));
    CHECK(t.cnt==1 && t.ccr[0]==1); // external-clock capture sees counted event
    CHECK(lq_st_timer_write(&t,32,0,14000));CHECK(lq_st_timer_write(&t,24,15,14000));
    CHECK(lq_st_timer_write(&t,32,1,14000));CHECK(lq_st_timer_itr(&t,2,2,2,15000) && t.capture_div[0]==1);
    CHECK(lq_st_timer_write(&t,32,0,15000) && !t.capture_div[0]);
    CHECK(lq_st_timer_write(&t,20,2,15000) && t.ccr[0]==2); // CCxG bypasses PSC and CCxE
    CHECK(lq_st_timer_clock(&t,15000,1000000,1,true,true) && t.held_reset && !t.sr && !t.ccmr[0]);
    CHECK(lq_st_timer_itr(&t,2,2,2,16000) && !t.sr);

    // Capture-compare pulse can relay through TRC without a GPIO or CPU read.
    LqStTimerLink g;const unsigned widths[]={32,16,16};CHECK(lq_st_timer_link_init(&g,3,widths,0,1000000,1));
    CHECK(lq_st_timer_link_route(&g,0,1,1));CHECK(lq_st_timer_link_route(&g,1,2,0));
    CHECK(lq_st_timer_link_clock(&g,0,1000000,1,7,0));
    wr(&g,0,4,0x20,0);wr(&g,0,44,3,0);
    wr(&g,1,8,0x10,0);wr(&g,1,24,3,0);wr(&g,1,32,1,0);wr(&g,1,4,0x30,0);
    wr(&g,2,8,7,0);wr(&g,2,0,1,0);wr(&g,1,0,1,0);wr(&g,0,0,1,0);
    LqStTimerLink fine=g;for(unsigned at=1;at<=20000;++at)CHECK(lq_st_timer_link_advance(&fine,at));
    CHECK(lq_st_timer_link_advance(&g,20000) && !memcmp(&g,&fine,sizeof(g)));
    CHECK(g.timer[1].ccr[0]==20 && (g.timer[1].sr&512) && g.timer[2].cnt==5);
}
int main(void){
    trc_capture();
    LqStTimerLink g;
    for(unsigned mms=1;mms<8;++mms)for(unsigned sms=4;sms<=7;++sms)for(unsigned offset=0;offset<2;++offset){
        const uint64_t origin=offset?1234:0;setup(&g,mms,sms,origin);LqStTimerLink fine=g;
        for(unsigned tick=1;tick<=100;++tick)CHECK(lq_st_timer_link_advance(&fine,origin+tick*1000));
        CHECK(lq_st_timer_link_advance(&g,origin+100000));CHECK(!memcmp(&g,&fine,sizeof(g)));
    }
    /* UEV continues to pulse while UIF remains set. A pulse is one source
     * kernel cycle wide, independent of PSC, and clocks a slave once. */
    setup(&g,2,7,0);CHECK(lq_st_timer_link_advance(&g,20000));CHECK(g.timer[0].cnt==0 && g.timer[1].cnt==5 && (g.timer[0].sr&1));
    setup(&g,2,4,0);CHECK(lq_st_timer_link_advance(&g,20000) && g.timer[1].cnt==0 && (g.timer[1].sr&64));
    setup(&g,2,6,0);CHECK(lq_st_timer_link_advance(&g,20000) && g.timer[1].cnt==4 && (g.timer[1].cr1&1));
    /* Arming a gate while the setup UG pulse is high includes its window. */
    setup(&g,2,5,0);CHECK(lq_st_timer_link_advance(&g,20000) && g.timer[1].cnt==5);
    setup(&g,3,7,0);CHECK(lq_st_timer_link_advance(&g,20000) && g.timer[1].cnt==5 && (g.timer[0].sr&2));
    setup(&g,4,5,0);CHECK(lq_st_timer_link_advance(&g,20000) && g.timer[1].cnt==5);
    /* Consecutive UEV strobes still count separately while the pulse level
     * is continuously high. CC1 capture strobes work with output disabled. */
    setup(&g,2,7,0);wr(&g,0,0,0,0);wr(&g,0,44,1,0);wr(&g,0,0,0x60,0);wr(&g,0,20,1,0);wr(&g,0,0,0x61,0);
    const unsigned initial=g.timer[1].cnt;CHECK(lq_st_timer_link_advance(&g,10000));CHECK(g.timer[1].cnt==(initial+10)%6);
    setup(&g,3,7,0);wr(&g,0,24,0x6001,0);wr(&g,0,32,1,0);
    const uint8_t masks[]={1,0};uint8_t levels[]={0,0};CHECK(lq_st_timer_link_inputs(&g,masks,levels,0));levels[0]=1;
    CHECK(lq_st_timer_link_inputs(&g,masks,levels,1));CHECK(lq_st_timer_link_advance(&g,1000));CHECK(g.timer[0].ccr[0]==1 && g.timer[1].cnt==1);
    uint32_t captured=0;CHECK(lq_st_timer_link_read(&g,0,52,1000,&captured) && captured==1 && g.timer[1].cnt==1);
    /* OCREF is independent of CCxE and output polarity. */
    for(unsigned mms=4;mms<8;++mms){setup(&g,mms,7,0);wr(&g,0,32,0x2222,0);CHECK(lq_st_timer_link_advance(&g,20000) && g.timer[1].cnt==5);}
    /* Software UG is immediate; a slave-reset TRGO is delayed one source
     * kernel cycle in this nominal model. Feedback with positive time is
     * not flattened into a same-time cascade. */
    setup(&g,0,4,0);CHECK(lq_st_timer_link_advance(&g,1500));const uint64_t before=g.timer[1].trgo_sequence;
    wr(&g,0,20,1,1500);CHECK(g.timer[1].cnt==0 && g.timer[1].trgo_pending && g.timer[1].trgo_sequence==before);
    CHECK(lq_st_timer_link_advance(&g,2000) && g.timer[1].trgo_sequence==before+1);
    /* Switching MMS before a delayed reset strobe matures must not leak
     * that old strobe into the newly selected OCREF source. */
    LqStTimer mux;CHECK(lq_st_timer_init(&mux,32,0,1000000,1));mux.trgo_observed=true;
    CHECK(lq_st_timer_clock(&mux,0,1000000,1,true,false));CHECK(lq_st_timer_itr(&mux,1,0,0,0));CHECK(lq_st_timer_write(&mux,8,4,0));
    CHECK(lq_st_timer_itr(&mux,1,1,1,0));const uint64_t oldSequence=mux.trgo_sequence;
    CHECK(lq_st_timer_write(&mux,4,0x40,0));CHECK(lq_st_timer_advance(&mux,1000));CHECK(mux.trgo_sequence==oldSequence && !lq_st_timer_trgo_level(&mux));
    /* Clock frequency and gating change the whole group atomically. */
    setup(&g,2,7,0);CHECK(lq_st_timer_link_clock(&g,1500,2000000,1,3,0));CHECK(lq_st_timer_link_advance(&g,2750) && g.timer[1].cnt==1);
    CHECK(lq_st_timer_link_clock(&g,3000,2000000,1,1,0));const unsigned paused=g.timer[1].cnt;
    CHECK(lq_st_timer_link_advance(&g,10000) && g.timer[1].cnt==paused);CHECK(lq_st_timer_link_clock(&g,10000,2000000,1,3,2));
    CHECK(g.timer[1].held_reset && g.timer[1].cnt==0 && g.timer[1].itr_valid==2);
    /* A disconnected producer retains lazy execution and old deadlines. */
    LqStTimer single;CHECK(lq_st_timer_init(&single,32,0,1000000,1));CHECK(lq_st_timer_clock(&single,0,1000000,1,true,false));
    CHECK(lq_st_timer_write(&single,20,1,0));uint64_t due=0;CHECK(lq_st_timer_deadline(&single,&due) && due==UINT64_MAX);
    /* Acyclic fanout snapshots do not depend on route array order. */
    const unsigned widths[]={32,16,16,32};CHECK(lq_st_timer_link_init(&g,4,widths,0,1000000,1));
    CHECK(lq_st_timer_link_route(&g,0,1,0));CHECK(lq_st_timer_link_route(&g,0,2,3));CHECK(lq_st_timer_link_clock(&g,0,1000000,1,15,0));
    wr(&g,0,44,1,0);wr(&g,0,4,0x20,0);wr(&g,0,20,1,0);
    for(unsigned i=1;i<=2;++i){wr(&g,i,8,((i==1?0:3)<<4)|7,0);wr(&g,i,0,1,0);}wr(&g,0,0,1,0);
    LqStTimerLink permuted=g;const LqStTimerRoute swap=permuted.route[0];permuted.route[0]=permuted.route[1];permuted.route[1]=swap;
    CHECK(lq_st_timer_link_advance(&g,100000));CHECK(lq_st_timer_link_advance(&permuted,100000));
    for(unsigned i=0;i<4;++i)CHECK(!memcmp(&g.timer[i],&permuted.timer[i],sizeof(g.timer[i])));
    CHECK(g.timer[1].cnt==50 && g.timer[2].cnt==50);
    const LqStTimerLink unchanged=g;CHECK(!lq_st_timer_link_route(&g,0,1,0));CHECK(!lq_st_timer_link_route(&g,1,1,2));CHECK(!memcmp(&g,&unchanged,sizeof(g)));
    g.timer[0].trgo_sequence=UINT64_MAX;g.sequence[0]=UINT64_MAX;const LqStTimerLink exhausted=g;
    CHECK(!lq_st_timer_link_write(&g,0,20,1,100000));CHECK(!memcmp(&g,&exhausted,sizeof(g)));
    uint32_t value=123;CHECK(!lq_st_timer_link_read(&g,4,0,100000,&value) && value==123);
    printf("STM32 link: checks=%u failures=%u mms=8 sms=4 chronological=1 fanout=atomic retime=1 rollback=1 msm=unsupported trc=4\n",checks,failures);
    return failures?1:0;
}
