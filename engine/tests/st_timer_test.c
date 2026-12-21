/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_timer.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
static void wr(LqStTimer *t,uint32_t at,uint32_t v,uint64_t now){CHECK(lq_st_timer_write(t,at,v,now));}
static uint32_t rd(LqStTimer *t,uint32_t at,uint64_t now){uint32_t v=0;CHECK(lq_st_timer_read(t,at,now,&v));return v;}
static void base(LqStTimer *t,unsigned bits,uint32_t psc,uint32_t arr){
    CHECK(lq_st_timer_init(t,bits,0,16000000,1));CHECK(lq_st_timer_clock(t,0,16000000,1,true,false));
    wr(t,40,psc,0);wr(t,44,arr,0);wr(t,20,1,0);wr(t,16,~1u,0);wr(t,12,1,0);wr(t,0,1,0);
}
static void deadline(LqStTimer *t,uint64_t expected){uint64_t at=0;CHECK(lq_st_timer_deadline(t,&at) && at==expected);}
int main(void){
    LqStTimer t;uint32_t value;CHECK(lq_st_timer_init(&t,32,0,16000000,1));
    CHECK(rd(&t,44,0)==0);wr(&t,44,10,0);CHECK(t.arr==UINT32_MAX);
    base(&t,32,15,99);deadline(&t,100000);
    CHECK(rd(&t,36,99999)==99 && !lq_st_timer_irq(&t));CHECK(t.psc_count==15);
    CHECK(rd(&t,36,100000)==0 && lq_st_timer_irq(&t));deadline(&t,UINT64_MAX);
    wr(&t,16,~1u,100001);CHECK(!lq_st_timer_irq(&t));deadline(&t,200000);
    base(&t,32,15,99);CHECK(lq_st_timer_clock(&t,50001,8000000,1,true,false));
    CHECK(t.cnt==50 && t.clock.phase_num==2 && t.clock.phase_den==125);deadline(&t,149999);
    CHECK((rd(&t,16,149998)&1)==0);CHECK((rd(&t,16,149999)&1)==1);
    /* Clock gate freezes counter/PSC, while the source oscillator keeps phase. */
    base(&t,16,0,99);CHECK(lq_st_timer_clock(&t,101,16000000,1,false,false));const uint32_t cnt=t.cnt;
    CHECK(rd(&t,36,10001)==0 && t.cnt==cnt);CHECK(lq_st_timer_clock(&t,10001,16000000,1,true,false));
    CHECK(rd(&t,36,10063)==cnt+1);
    CHECK(lq_st_timer_clock(&t,10064,16000000,1,true,true));CHECK(t.arr==65535 && !t.cr1 && !lq_st_timer_irq(&t));
    wr(&t,0,1,10065);CHECK(rd(&t,0,10065)==0 && !t.cr1);CHECK(lq_st_timer_clock(&t,10066,16000000,1,true,false));
    CHECK(rd(&t,44,10066)==65535);
    /* PSC is always buffered; ARR uses ARPE. The first old-period update
     * loads both shadows, then subsequent periods use their new values. */
    base(&t,16,15,99);wr(&t,0,129,1000);wr(&t,40,7,1000);wr(&t,44,49,1000);
    CHECK(t.active_psc==15 && t.active_arr==99 && rd(&t,44,1000)==49);deadline(&t,100000);
    CHECK(rd(&t,36,100000)==0 && t.active_psc==7 && t.active_arr==49);
    wr(&t,16,0,100000);deadline(&t,125000);CHECK(rd(&t,36,124999)==49);
    /* UDIS blocks reload/flag/OPM, but not ordinary counter wrap or UG reset. */
    base(&t,16,0,9);wr(&t,0,11,0);wr(&t,40,1,0);wr(&t,20,1,0);
    CHECK(t.active_psc==0 && !t.sr);deadline(&t,UINT64_MAX);
    CHECK(rd(&t,36,1000)==6 && (t.cr1&1));wr(&t,0,9,1000);deadline(&t,1250);
    CHECK(rd(&t,36,2000)==0 && !(t.cr1&1) && t.active_psc==1 && lq_st_timer_irq(&t));
    wr(&t,0,4,2000);wr(&t,16,0,2000);wr(&t,40,3,2000);wr(&t,20,1,2000);
    CHECK(t.active_psc==3 && !t.sr && !t.cnt && !t.psc_count);
    /* Downcount reload/underflow and software update direction. */
    base(&t,32,0,3);wr(&t,0,16,0);wr(&t,20,1,0);wr(&t,16,0,0);wr(&t,0,17,0);
    CHECK(t.cnt==3);deadline(&t,250);CHECK(rd(&t,36,63)==2);CHECK(rd(&t,36,250)==3 && lq_st_timer_irq(&t));
    /* ARR=0 blocks counting. Silent late materialization retains state. */
    base(&t,16,0,0);CHECK(rd(&t,36,1000000)==0 && !t.sr);deadline(&t,UINT64_MAX);
    base(&t,16,0,9);CHECK(rd(&t,36,UINT64_C(1000000000000))==0 && (t.sr&1)==1);
    /* Immediate ARR below CNT misses the compare until physical wrap and
     * the next ARR match. Physical wrap alone does not create UEV here. */
    base(&t,16,0,99);CHECK(rd(&t,36,3125)==50);wr(&t,44,9,3125);deadline(&t,4096625);
    CHECK((rd(&t,16,4096000)&1)==0 && t.cnt==0);CHECK((rd(&t,16,4096625)&1)==1 && t.cnt==0);
    /* Rational APB rates are consumed exactly, including after retiming. */
    base(&t,16,0,3);CHECK(lq_st_timer_clock(&t,0,15625,2,true,false));deadline(&t,512000);
    CHECK(lq_st_timer_clock(&t,1,16000000,1,true,false));deadline(&t,251);
    const LqStTimer before=t;value=123;
    CHECK(!lq_st_timer_read(&t,1,2,&value) && value==123 && !memcmp(&t,&before,sizeof(t)));
    const uint32_t invalid[][2]={{0,0x400},{0,0x300},{4,1},{8,0x80},{12,0x100},{20,32},{24,3},{32,4},{48,0}};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);++i){CHECK(!lq_st_timer_write(&t,invalid[i][0],invalid[i][1],2));CHECK(!memcmp(&t,&before,sizeof(t)));}
    CHECK(!lq_st_timer_clock(&t,2,0,1,true,false) && !memcmp(&t,&before,sizeof(t)));
    CHECK(!lq_st_timer_advance(&t,0) && !memcmp(&t,&before,sizeof(t)));
    CHECK(!lq_st_timer_init(&t,8,0,16000000,1) && !memcmp(&t,&before,sizeof(t)));
    printf("STM32 timer IP: checks=%u failures=%u widths=16,32 psc=shadow arr=preload irq=level phase=preserved gate=counter reset=held\n",checks,failures);
    return failures!=0;
}
