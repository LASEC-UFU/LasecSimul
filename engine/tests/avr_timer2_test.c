/* Closed-form counter reference; flag timeline independent of orbit skipping.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "timer2.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
#define W(a,v,c) CHECK(!lq_avr_timer2_write(&t,a,(uint8_t)(v),c))
static unsigned count_at(unsigned m,unsigned start,unsigned top,unsigned n){
    if(m==1){unsigned p=(start+n)%510;return p<=255?p:510-p;}
    if(m==2){unsigned first=start<top?top-start+1:start==top?257:256-start;
        return n<first?(start+n)%256:(n-first)%(top+1);}
    unsigned first=start<=top?top-start+1:256-start;
    return n<first?(start+n)%256:(n-first)%(top+1);
}
static unsigned flags_at(unsigned m,unsigned start,unsigned top,unsigned n){
    unsigned flags=0,stop=n<1533?n:1533;
    for(unsigned i=1;i<=stop;++i){
        unsigned old=count_at(m,start,top,i-1),now=count_at(m,start,top,i);
        if(i>1){if(old==71)flags|=2;if(old==19)flags|=4;}
        if(m==1){if(old==1 && !now)flags|=1;}
        else if(m==0 || m==2){if(old==255 && !now)flags|=1;}
        else if(old==top && !now)flags|=1;
    }return flags;
}
int main(void){
    const unsigned modes[]={0,1,2,3,7},divs[]={1,8,32,64,128,256,1024},samples[]={0,1,2,255,510,1025,65537};
    unsigned waves=0,deadlines=0,partitions=0;
    for(unsigned mi=0;mi<5;++mi)for(unsigned d=0;d<7;++d)for(unsigned start=0;start<256;++start){
        const unsigned m=modes[mi],top=m==2 || m==7?71:255;
        for(unsigned sample=0;sample<7;++sample){
            LqAvrTimer2 t;CHECK(!lq_avr_timer2_init(&t,"atmega328p"));W(0xb3,71,0);W(0xb4,19,0);W(0xb2,start,0);
            W(0xb0,m&3,0);W(0xb1,(d+1)|((m&4)<<1),7);const unsigned n=samples[sample];
            uint64_t first=((uint64_t)7/divs[d]+1)*divs[d],at=n?first+(uint64_t)(n-1)*divs[d]:7;
            CHECK(!lq_avr_timer2_advance(&t,at));CHECK(t.counter==count_at(m,start,top,n) && t.flags==flags_at(m,start,top,n));++waves;
        }
        LqAvrTimer2 t;CHECK(!lq_avr_timer2_init(&t,"atmega328p"));W(0xb3,71,0);W(0xb4,19,0);W(0xb2,start,0);
        W(0xb0,m&3,0);W(0xb1,(d+1)|((m&4)<<1),7);
        if(m==1 || m==3 || m==7)W(0xb4,23,7);
        const LqAvrTimer2 before=t;uint64_t due=0;CHECK(!lq_avr_timer2_deadline(&t,&due) && !memcmp(&before,&t,sizeof(t)));
        CHECK(due>7 && due!=UINT64_MAX);LqAvrTimer2 probe=t;
        CHECK(!lq_avr_timer2_advance(&probe,due-1) && !probe.flags);CHECK(!lq_avr_timer2_advance(&probe,due) && probe.flags);++deadlines;
        LqAvrTimer2 split=t;CHECK(!lq_avr_timer2_advance(&t,UINT64_MAX));
        for(unsigned c=8;c<1033;++c)CHECK(!lq_avr_timer2_advance(&split,c));
        CHECK(!lq_avr_timer2_advance(&split,UINT64_MAX) && !memcmp(&split,&t,sizeof(t)));++partitions;
    }
    LqAvrTimer2 t;CHECK(!lq_avr_timer2_init(&t,"atmega328p"));W(0xb4,255,0);W(0xb0,1,0);W(0xb1,1,0);
    W(0xb4,10,100);W(0x37,7,100);CHECK(!lq_avr_timer2_advance(&t,254) && t.active[1]==255 && !(t.flags&4));
    CHECK(!lq_avr_timer2_advance(&t,255) && t.active[1]==10 && !(t.flags&4));
    CHECK(!lq_avr_timer2_advance(&t,256) && (t.flags&4));W(0x37,7,256);
    CHECK(!lq_avr_timer2_advance(&t,500) && !(t.flags&4));CHECK(!lq_avr_timer2_advance(&t,501) && (t.flags&4));
    CHECK(!lq_avr_timer2_advance(&t,510) && !t.counter && !t.down && (t.flags&1));
    /* Fast TOP zero/one and suppression affect OCF, not the PWM TOP edge. */
    const unsigned tops[]={0,1,254,255};
    for(unsigned i=0;i<4;++i){
        CHECK(!lq_avr_timer2_init(&t,"atmega328p"));W(0xb3,tops[i],0);W(0xb2,tops[i],0);W(0xb0,3,0);W(0xb1,9,0);
        CHECK(!lq_avr_timer2_advance(&t,1) && !t.counter && t.flags==1);
    }
    /* Different resets: PSRASY affects Timer2; PSRSYNC is refused by this
     * half of the shared register and dispatched separately by the Core. */
    CHECK(!lq_avr_timer2_init(&t,"atmega328p"));W(0xb1,3,7);CHECK(!lq_avr_timer2_advance(&t,32) && t.counter==1);
    W(0x43,2,33);CHECK(!t.gtccr && !t.phase);CHECK(!lq_avr_timer2_advance(&t,64) && t.counter==1);
    CHECK(!lq_avr_timer2_advance(&t,65) && t.counter==2);W(0x43,0x82,66);
    CHECK(!lq_avr_timer2_advance(&t,10001) && !t.phase && t.counter==2 && t.gtccr==0x82);
    W(0x43,0,10001);CHECK(!lq_avr_timer2_advance(&t,10033) && t.counter==3);
    W(0xb1,0,10033);W(0xb6,0x9f,10033);uint8_t v=99;CHECK(!lq_avr_timer2_read(&t,0xb6,10033,&v) && !v);
    for(unsigned f=0;f<8;++f)for(unsigned value=0;value<256;++value){
        t.flags=(uint8_t)f;W(0x37,value,10033);CHECK(t.flags==(f&~value));
        t.flags=(uint8_t)f;W(0x70,value,10033);CHECK(t.mask==(value&7));
        uint64_t levels=0;CHECK(!lq_avr_timer2_irqs(&t,&levels));const unsigned lines[]={8,6,7};uint64_t expected=0;
        for(unsigned i=0;i<3;++i)if(t.flags&t.mask&(1u<<i))expected|=UINT64_C(1)<<lines[i];
        CHECK(levels==expected);
    }
    for(unsigned i=0;i<3;++i){const unsigned lines[]={8,6,7};t.flags=7;
        CHECK(!lq_avr_timer2_accept_irq(&t,lines[i],10033) && t.flags==(7u&~(1u<<i)));}
    const LqAvrTimer2 before=t;v=99;
    const unsigned bad[]={0x35,0x36,0x44,0xb5,0xb7};
    for(unsigned i=0;i<5;++i)CHECK(lq_avr_timer2_read(&t,(uint16_t)bad[i],99999,&v)==-ENOTSUP && v==99 && !memcmp(&t,&before,sizeof(t)));
    CHECK(lq_avr_timer2_write(&t,0xb6,0x20,99999)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
    CHECK(lq_avr_timer2_write(&t,0xb6,0x40,99999)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
    CHECK(lq_avr_timer2_write(&t,0xb0,0x80,99999)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
    CHECK(lq_avr_timer2_write(&t,0xb1,8,99999)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
    CHECK(lq_avr_timer2_write(&t,0x43,1,99999)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
    CHECK(lq_avr_timer2_accept_irq(&t,0,99999)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
    CHECK(lq_avr_timer2_read(&t,0xb2,1,&v)==-ERANGE && v==99 && !memcmp(&t,&before,sizeof(t)));
    CHECK(lq_avr_timer2_init(&t,"atmega32u4")==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
    CHECK(!lq_avr_timer2_init(&t,"atmega328p"));W(0xb3,71,0);W(0xb4,200,0);W(0xb0,2,0);W(0xb1,1,0);t.flags=3;
    uint64_t due=0;CHECK(!lq_avr_timer2_deadline(&t,&due) && due==UINT64_MAX);
    CHECK(!lq_avr_timer2_init(&t,"atmega328p"));W(0xb1,7,UINT64_MAX-3);
    CHECK(!lq_avr_timer2_deadline(&t,&due) && due==UINT64_MAX);
    printf("AVR Timer2: waveformCases=%u deadlines=%u domainPartitions=%u divisors=1,8,32,64,128,256,1024 PSRASY=separate flags=W1C IRQ=8,6,7 async=refused failures=atomic\n",waves,deadlines,partitions);
    return 0;
}
