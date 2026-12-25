/* Separate half-cycle pipeline, triangular counter and shared-TEMP oracles.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "timer4.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static void init(LqAvrTimer4* t){CHECK(!lq_avr_timer4_init(t,"atmega32u4"));}
static void advance(LqAvrTimer4* t,uint64_t h){CHECK(!lq_avr_timer4_advance(t,h));}
static void wr(LqAvrTimer4* t,unsigned a,unsigned v,uint64_t h){CHECK(!lq_avr_timer4_write(t,(uint16_t)a,(uint8_t)v,h));}
static unsigned rd(LqAvrTimer4* t,unsigned a,uint64_t h){uint8_t v=0xee;CHECK(!lq_avr_timer4_read(t,(uint16_t)a,h,&v));return v;}
static void word(LqAvrTimer4* t,unsigned a,unsigned v,uint64_t h){wr(t,0xbf,v/256,h);wr(t,a,v%256,h);}
static uint64_t irq(LqAvrTimer4* t){uint64_t v=0;CHECK(!lq_avr_timer4_irqs(t,&v));return v;}
static uint64_t due(LqAvrTimer4* t){uint64_t h=0;CHECK(!lq_avr_timer4_deadline(t,&h));return h;}
static void reject(LqAvrTimer4* t,unsigned a,unsigned v,uint64_t h){const LqAvrTimer4 old=*t;CHECK(lq_avr_timer4_write(t,(uint16_t)a,(uint8_t)v,h)<0 && !memcmp(t,&old,sizeof(old)));}
/* No model tick/advance helper in this reference. Clock edges are enumerated
 * as half=2*div*k-1. Control/TOP are synchronized at half=3, observed at +3.
 * Single slope is an integer remainder; dual slope reflects around TOP. */
static unsigned counter(unsigned kind,unsigned top,uint64_t n){unsigned span=kind==2?2*top:top+1;unsigned pos=(unsigned)(n%span);return kind==2 && pos>top?2*top-pos:pos;}
int main(void){
    unsigned timelines=0,high_cases=0;
    for(unsigned kind=0;kind<3;++kind)for(unsigned select=1;select<=15;++select)
    for(unsigned resolution=0;resolution<4;++resolution){
        const unsigned tops[]={3,255,511,1023},top=tops[resolution],div=1u<<(select-1);LqAvrTimer4 t;init(&t);
        word(&t,0xd1,top,0);word(&t,0xcf,top/3,0);word(&t,0xd0,top/2,0);word(&t,0xd2,top,0);
        wr(&t,0xc3,kind==2?1:0,0);wr(&t,0xc0,kind?3:0,0);wr(&t,0xc2,kind?1:0,0);wr(&t,0xc1,select,0);wr(&t,0x72,0xe4,0);
        CHECK(rd(&t,0xd1,0)==top%256 && rd(&t,0xbf,0)==top/256 && rd(&t,0xc1,0)==select && rd(&t,0xbe,0)==0);
        const uint64_t first=(uint64_t)(4/(2*div)+1)*(2*div)-1;uint8_t flags=0;
        for(unsigned n=1;n<=4*(top+1)+4;++n){
            const uint64_t at=first+(uint64_t)(n-1)*2*div;const unsigned old=counter(kind,top,n-1),value=counter(kind,top,n);
            advance(&t,at+2);CHECK(t.visible.counter==old);
            if(old==top/3)flags|=64;
            if(old==top/2)flags|=32;
            if(old==top)flags|=128;
            if(!value)flags|=4;
            advance(&t,at+3);CHECK(rd(&t,0xbe,at+3)==value%256 && rd(&t,0xbf,at+3)==value/256);
            CHECK(rd(&t,0x39,at+3)==flags);const uint64_t bits=((flags&64)?UINT64_C(1)<<37:0)|((flags&32)?UINT64_C(1)<<38:0)|((flags&128)?UINT64_C(1)<<39:0)|((flags&4)?UINT64_C(1)<<40:0);CHECK(irq(&t)==bits);++timelines;
        }
    }
    /* High-byte latch is shared, including OCR reads, and persists on low
     * writes. Software counter writes always force upward and suppress one
     * compare, including the same value as OCR at the first clock. */
    for(unsigned a=0;a<4;++a)for(unsigned lo=0;lo<256;++lo){
        LqAvrTimer4 t;init(&t);wr(&t,0xbf,a,0);wr(&t,0xcf,lo,0);wr(&t,0xd0,255-lo,0);CHECK(rd(&t,0xcf,0)==lo && rd(&t,0xbf,0)==a);CHECK(rd(&t,0xd0,0)==255-lo && rd(&t,0xbf,0)==a);++high_cases;
    }
    {
        LqAvrTimer4 t;init(&t);word(&t,0xbe,700,0);CHECK(rd(&t,0xbe,5)==0);CHECK(rd(&t,0xbe,6)==188 && rd(&t,0xbf,6)==2);
        word(&t,0xcf,3,6);CHECK(rd(&t,0xcf,6)==3 && rd(&t,0xbf,6)==0);wr(&t,0xd0,7,6);CHECK(rd(&t,0xd0,6)==7 && rd(&t,0xbf,6)==0);
        word(&t,0xd1,0,6);CHECK(rd(&t,0xd1,6)==3);word(&t,0xd1,2,6);CHECK(rd(&t,0xd1,6)==3);advance(&t,12);CHECK(t.logic.counter==700);
        init(&t);word(&t,0xcf,7,0);word(&t,0xd0,900,0);word(&t,0xd2,900,0);word(&t,0xbe,7,0);wr(&t,0xc1,1,0);
        advance(&t,8);CHECK(!(rd(&t,0x39,8)&64));CHECK(t.logic.counter==9);advance(&t,2*1024+8);CHECK(rd(&t,0x39,t.half)&64);
    }
    /* W1C/ACK traverse the same input and output synchronizers. Masks are
     * CPU-side and cannot change a stored flag. Acknowledge clears one source. */
    {
        LqAvrTimer4 t;init(&t);wr(&t,0xc1,1,0);wr(&t,0x72,0xe4,0);advance(&t,8);CHECK(rd(&t,0x39,8)==0xe0 && irq(&t)==((UINT64_C(7)<<37)));
        wr(&t,0x72,0,8);CHECK(!irq(&t));wr(&t,0x72,0xe4,8);CHECK(!lq_avr_timer4_accept_irq(&t,37,8));CHECK(irq(&t)&(UINT64_C(1)<<37));
        advance(&t,13);CHECK(irq(&t)&(UINT64_C(1)<<37));advance(&t,14);CHECK(!(irq(&t)&(UINT64_C(1)<<37)) && (irq(&t)&(UINT64_C(1)<<38)));
        wr(&t,0x39,32,14);advance(&t,20);CHECK(rd(&t,0x39,20)==128);wr(&t,0x39,0,20);advance(&t,26);CHECK(rd(&t,0x39,26)==128);
        CHECK(!lq_avr_timer4_accept_irq(&t,39,26));advance(&t,32);CHECK(!rd(&t,0x39,32));CHECK(due(&t)==518);advance(&t,517);CHECK(!irq(&t));advance(&t,518);CHECK(irq(&t)==(UINT64_C(1)<<40));
    }
    /* PSR4 resets only the prescaler: no immediate counter zeroing. A stop
     * keeps its independent prescaler running; restarts retain its phase. */
    {
        LqAvrTimer4 a,b;init(&a);init(&b);wr(&a,0xc1,7,0);wr(&b,0xc1,7|64,0);
        advance(&a,130);advance(&b,130);CHECK(a.visible.counter==1 && b.visible.counter==0);advance(&b,134);CHECK(b.visible.counter==1 && rd(&b,0xc1,134)==7);
        wr(&a,0xc1,0,130);advance(&a,200);wr(&a,0xc1,7,200);advance(&a,258);CHECK(a.visible.counter==2);
        init(&a);wr(&a,0xc1,7,0);advance(&a,500);CHECK(a.logic.counter==3);wr(&a,0xc1,7|64,500);advance(&a,503);CHECK(a.logic.counter==3 && a.logic.phase==0);advance(&a,631);CHECK(a.logic.counter==4);
    }
    /* Fast buffers update on TOP->BOTTOM, dual buffers on BOTTOM, locked
     * whole sets wait for release and a boundary. Readback remains immediate. */
    for(unsigned kind=1;kind<=2;++kind){
        LqAvrTimer4 t;init(&t);word(&t,0xd1,7,0);wr(&t,0xc0,3,0);wr(&t,0xc2,1,0);wr(&t,0xc3,kind==2?1:0,0);wr(&t,0xc1,1,0);advance(&t,10);
        wr(&t,0xc4,128,10);word(&t,0xcf,3,10);word(&t,0xd0,4,10);word(&t,0xd1,9,10);word(&t,0xd2,5,10);CHECK(rd(&t,0xd1,10)==9);
        advance(&t,80);CHECK(t.logic.active[2]==7 && t.visible.active[2]==7);wr(&t,0xc4,0,80);advance(&t,120);
        CHECK(t.logic.active[0]==3 && t.logic.active[1]==4 && t.logic.active[2]==9 && t.logic.active[3]==5);
    }
    {
        LqAvrTimer4 t;init(&t);word(&t,0xd1,7,0);wr(&t,0xc0,3,0);wr(&t,0xc3,1,0);wr(&t,0xc1,1,0);advance(&t,20);CHECK(t.logic.down);
        word(&t,0xbe,3,20);advance(&t,23);CHECK(t.logic.counter==3 && !t.logic.down);advance(&t,25);CHECK(t.logic.counter==4 && !t.logic.down);
    }
    for(unsigned kind=0;kind<3;++kind){
        LqAvrTimer4 t;init(&t);word(&t,0xd1,7,0);wr(&t,0xc0,kind?3:0,0);wr(&t,0xc3,kind==2?1:0,0);wr(&t,0xc1,1,0);word(&t,0xbe,1017,0);
        for(unsigned n=1;n<=40;++n){const unsigned expected=n<=7?(1017+n)%1024:counter(kind,7,n-7);advance(&t,5+2*(n-1)+3);CHECK(t.visible.counter==expected);CHECK(((t.visible.flags&4)!=0)==(n>=7));}
    }
    /* Clocked-domain partitions, software values above TOP, and mode changes
     * are compared over the whole uint64 domain with constant work. */
    for(unsigned kind=0;kind<3;++kind)for(unsigned exceptional=0;exceptional<3;++exceptional){
        LqAvrTimer4 all;init(&all);word(&all,0xd1,7,0);wr(&all,0xc0,kind?3:0,0);wr(&all,0xc3,kind==2?1:0,0);wr(&all,0xc1,15,0);
        if(exceptional)word(&all,0xbe,exceptional==1?7:1017,0);
        advance(&all,6);LqAvrTimer4 split=all;advance(&all,UINT64_MAX-1);
        for(unsigned i=0;i<64;++i)advance(&split,6+(UINT64_MAX-7)/64*i);
        advance(&split,UINT64_MAX-1);CHECK(!memcmp(&all,&split,sizeof(all)));
    }
    {
        LqAvrTimer4 t;init(&t);const unsigned bad[]={0xc5,0xd3,0x43,0x73};uint8_t value=0xee;
        for(unsigned i=0;i<4;++i){const LqAvrTimer4 old=t;CHECK(lq_avr_timer4_read(&t,(uint16_t)bad[i],100,&value)<0 && !memcmp(&t,&old,sizeof(t)) && value==0xee);}
        reject(&t,0xc0,0x80,100);reject(&t,0xc1,0x80,100);reject(&t,0xc3,2,100);reject(&t,0xc3,64,100);reject(&t,0xc4,64,100);reject(&t,0xd4,1,100);reject(&t,0xbf,4,100);
        CHECK(!lq_avr_timer4_advance(&t,30));reject(&t,0xc1,1,29);reject(&t,0xc1,1,UINT64_MAX-2);
        const LqAvrTimer4 old=t;CHECK(lq_avr_timer4_advance(&t,UINT64_MAX)<0 && !memcmp(&old,&t,sizeof(t)));
        init(&t);for(unsigned i=0;i<16;++i)wr(&t,0xc1,i%16,0);reject(&t,0xc1,0,0);advance(&t,6);CHECK(!t.pending);
    }
    printf("AVR Timer4: timelines=%u highCases=%u divisors=15 modes=3 sync=3+3 halves IRQ=37/38/39/40 lock=boundary partitions=9 failures=atomic\n",timelines,high_cases);return 0;
}
