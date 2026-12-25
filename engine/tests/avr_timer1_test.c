/* Closed-form waveform reference and independent byte/IRQ contracts.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "timer1.h"
#include "timer0.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
/* The waveform oracle below uses symbolic Timer1 coordinates. Translation is
 * confined to this harness; production Timer3 must reject those aliases. */
static unsigned test_unit=1;
static int init_profile(LqAvrTimer1* t,const char* name){return test_unit==3?lq_avr_timer3_init(t,name):lq_avr_timer1_init(t,name);}
static uint16_t native_address(const LqAvrTimer1* t,uint16_t a){
    if(t->unit!=3)return a;
    return a==0x36?0x38:a==0x6f?0x71:a>=0x80 && a<=0x8d?(uint16_t)(a+0x10):a;
}
static int read_profile(void* opaque,uint16_t a,uint64_t cycle,uint8_t* v){return lq_avr_timer1_read(opaque,native_address(opaque,a),cycle,v);}
static int write_profile(void* opaque,uint16_t a,uint8_t v,uint64_t cycle){return lq_avr_timer1_write(opaque,native_address(opaque,a),v,cycle);}
static int native_contract(void){
    LqAvrTimer1 a,b,before;uint8_t v=99;
    CHECK(!lq_avr_timer1_init(&a,"atmega32u4") && !lq_avr_timer3_init(&b,"atmega32u4"));
    const uint8_t expected[]={34,31,32,33,30};CHECK(!memcmp(b.irq,expected,sizeof(expected)));
    CHECK(!lq_avr_timer1_write(&a,0x85,0x12,0));CHECK(!lq_avr_timer1_write(&b,0x95,0x34,0));
    CHECK(!lq_avr_timer1_write(&a,0x84,0x56,0));CHECK(!lq_avr_timer1_write(&b,0x94,0x78,0));
    CHECK(a.counter==0x1256 && b.counter==0x3478 && a.temp==0x12 && b.temp==0x34);
    const unsigned refused[]={0x36,0x6f,0x80,0x81,0x84,0x8d,0x93,0x9e};before=b;
    for(unsigned i=0;i<sizeof(refused)/sizeof(*refused);++i){
        CHECK(lq_avr_timer1_read(&b,(uint16_t)refused[i],100,&v)==-ENOTSUP && v==99 && !memcmp(&b,&before,sizeof(b)));
        CHECK(lq_avr_timer1_write(&b,(uint16_t)refused[i],1,100)==-ENOTSUP && !memcmp(&b,&before,sizeof(b)));
    }
    CHECK(lq_avr_timer3_init(&b,"atmega328p")==-ENOTSUP && !memcmp(&b,&before,sizeof(b)));
    for(unsigned i=0;i<5;++i){
        const unsigned masks[]={1,2,4,8,32};uint64_t lines=0;b.flags=b.mask=0x2f;
        CHECK(!lq_avr_timer1_accept_irq(&b,expected[i],0) && b.flags==(0x2f&~masks[i]));
        CHECK(!lq_avr_timer1_irqs(&b,&lines));uint64_t want=0;
        for(unsigned j=0;j<5;++j)if(i!=j)want|=UINT64_C(1)<<expected[j];
        CHECK(lines==want);
    }
    return 0;
}
#define lq_avr_timer1_init init_profile
#define lq_avr_timer1_read read_profile
#define lq_avr_timer1_write write_profile
#define W(a,v,c) CHECK(!lq_avr_timer1_write(&t,a,(uint8_t)(v),c))
static int word_write(LqAvrTimer1* t,unsigned a,unsigned value,uint64_t cycle)
{return lq_avr_timer1_write(t,(uint16_t)(a+1),(uint8_t)(value/256),cycle) || lq_avr_timer1_write(t,(uint16_t)a,(uint8_t)value,cycle);}
static unsigned counter_at(unsigned m,unsigned start,unsigned limit,unsigned n)
{
    if(m>=1 && m<=3){unsigned p=(start+n)%(2*limit);return p<=limit?p:2*limit-p;}
    if(m==4){unsigned first=start<=limit?limit-start+1:65536-start;
        if(start==limit && limit<65535)first=65537;
        return n<first?(start+n)%65536:(n-first)%(limit+1);}
    return (start+n)%(limit+1);
}
static unsigned flags_at(unsigned m,unsigned start,unsigned limit,const unsigned* ocr,unsigned channels,unsigned n)
{
    unsigned flags=0;
    for(unsigned i=1;i<=n;++i){
        unsigned old=counter_at(m,start,limit,i-1),value=counter_at(m,start,limit,i);
        if(i>1)for(unsigned channel=0;channel<channels;++channel)if(old==ocr[channel])flags|=2u<<channel;
        if(m>=1 && m<=3){if(old==1 && !value)flags|=1;}
        else if(m==0 || m==4){if(old==65535 && !value)flags|=1;}
        else if(old==limit && !value)flags|=1;
    }return flags;
}
int main(void)
{
    CHECK(!native_contract());
    const unsigned divisors[]={1,8,64,256,1024},samples[]={0,1,2,255,510,1025,65536,65537};
    unsigned waves=0,latches=0,deadlines=0,partitions=0;
    for(unsigned model=0;model<3;++model){const char* name=model?"atmega32u4":"atmega328p";test_unit=model==2?3:1;
        for(unsigned m=0;m<8;++m)for(unsigned d=0;d<5;++d){
            unsigned limit=m==0?65535:m==4?291:(1u<<(8+(m-1)%4))-1;
            const unsigned starts[]={0,1,2,limit/2,limit-1,limit};
            for(unsigned s=0;s<6;++s)for(unsigned sample=0;sample<8;++sample){
                LqAvrTimer1 t;CHECK(!lq_avr_timer1_init(&t,name));
                unsigned start=starts[s],n=samples[sample],ocr[]={m==4?limit:limit-1,1,limit};
                for(unsigned c=0;c<t.channels;++c)CHECK(!word_write(&t,0x88+2*c,ocr[c],0));
                CHECK(!word_write(&t,0x84,start,0));W(0x80,m&3,0);W(0x81,(d+1)|((m&4)<<1),7);
                const uint64_t first=((uint64_t)7/divisors[d]+1)*divisors[d],cycle=n?first+(uint64_t)(n-1)*divisors[d]:7;
                CHECK(!lq_avr_timer1_advance(&t,cycle));
                CHECK(t.counter==counter_at(m,start,limit,n) && t.flags==flags_at(m,start,limit,ocr,t.channels,n));++waves;
            }
            /* A pure deadline must name the first newly set flag. */
            LqAvrTimer1 t;CHECK(!lq_avr_timer1_init(&t,name));CHECK(!word_write(&t,0x88,m==4?291:17,0));
            CHECK(!word_write(&t,0x8a,13,0));CHECK(!word_write(&t,0x84,0,0));W(0x80,m&3,0);W(0x81,(d+1)|((m&4)<<1),7);
            const LqAvrTimer1 before=t;uint64_t due=0;CHECK(!lq_avr_timer1_deadline(&t,&due) && !memcmp(&t,&before,sizeof(t)) && due>7 && due!=UINT64_MAX);
            CHECK(!lq_avr_timer1_advance(&t,due-1) && !t.flags);CHECK(!lq_avr_timer1_advance(&t,due) && t.flags);++deadlines;
            /* Whole-domain leaps and arbitrary partitions retain identical state. */
            CHECK(!lq_avr_timer1_init(&t,name));CHECK(!word_write(&t,0x88,m==4?291:17,0));CHECK(!word_write(&t,0x8a,13,0));
            W(0x80,m&3,0);W(0x81,(d+1)|((m&4)<<1),7);if(m!=0 && m!=4)CHECK(!word_write(&t,0x8a,23,8));
            LqAvrTimer1 split=t;CHECK(!lq_avr_timer1_advance(&t,UINT64_MAX));
            for(unsigned c=9;c<2000;++c)CHECK(!lq_avr_timer1_advance(&split,c));
            CHECK(!lq_avr_timer1_advance(&split,UINT64_MAX) && !memcmp(&split,&t,sizeof(t)));++partitions;
            if(m!=0 && m!=4){
                CHECK(!lq_avr_timer1_init(&t,name));CHECK(!word_write(&t,0x8a,2,0));W(0x80,m&3,0);W(0x81,(d+1)|((m&4)<<1),7);
                CHECK(!word_write(&t,0x8a,limit,37));t.flags=(uint8_t)((model?15:7)&~4u);
                LqAvrTimer1 scan=t;const LqAvrTimer1 snapshot=t;uint64_t expected=UINT64_MAX;
                uint64_t first_edge=t.cycle+divisors[d]-t.phase%divisors[d];
                for(unsigned i=0;i<4*limit+4;++i){uint64_t at=first_edge+(uint64_t)i*divisors[d];CHECK(!lq_avr_timer1_advance(&scan,at));if(scan.flags!=t.flags){expected=at;break;}}
                CHECK(!lq_avr_timer1_deadline(&t,&due) && due==expected && !memcmp(&t,&snapshot,sizeof(t)));++deadlines;
            }
        }
        LqAvrTimer1 rollover;CHECK(!lq_avr_timer1_init(&rollover,name));CHECK(!word_write(&rollover,0x84,255,0));
        CHECK(!lq_avr_timer1_write(&rollover,0x81,1,0));uint8_t low=0,high=99;
        CHECK(!lq_avr_timer1_read(&rollover,0x84,0,&low) && low==255);
        CHECK(!lq_avr_timer1_read(&rollover,0x85,1,&high) && high==0 && rollover.counter==256);
        for(unsigned value=0;value<65536;++value){
            LqAvrTimer1 t;uint8_t v=99;CHECK(!lq_avr_timer1_init(&t,name));CHECK(!word_write(&t,0x84,value,0));
            CHECK(t.counter==value);CHECK(!lq_avr_timer1_read(&t,0x84,0,&v) && v==(value%256));
            W(0x89,0x5a,0);CHECK(!t.ocr[0]);CHECK(!lq_avr_timer1_read(&t,0x85,0,&v) && v==0x5a); /* shared TEMP interference */
            W(0x88,0x36,0);W(0x85,0xa7,0);CHECK(t.counter==value);CHECK(!lq_avr_timer1_read(&t,0x89,0,&v) && v==0x5a);
            CHECK(!lq_avr_timer1_read(&t,0x85,0,&v) && v==0xa7);++latches;
        }
        /* Explicit phase TOP transfer, old comparator held for one edge. */
        LqAvrTimer1 t;uint8_t v=99;CHECK(!lq_avr_timer1_init(&t,name));CHECK(!word_write(&t,0x8a,255,0));W(0x80,1,0);W(0x81,1,0);
        CHECK(!word_write(&t,0x8a,10,100));W(0x36,0xff,100);
        CHECK(!lq_avr_timer1_advance(&t,254) && t.counter==254 && t.active[1]==255 && !(t.flags&4));
        CHECK(!lq_avr_timer1_advance(&t,255) && t.counter==255 && t.active[1]==10 && !(t.flags&4));
        CHECK(!lq_avr_timer1_advance(&t,256) && t.counter==254 && (t.flags&4));W(0x36,0xff,256);
        CHECK(!lq_avr_timer1_advance(&t,500) && t.counter==10 && !(t.flags&4));
        CHECK(!lq_avr_timer1_advance(&t,501) && t.counter==9 && (t.flags&4));
        CHECK(!lq_avr_timer1_advance(&t,510) && !t.counter && (t.flags&1));
        /* Capture is edge-selected, independently masked, W1C and acknowledged. */
        CHECK(!lq_avr_timer1_init(&t,name));CHECK(!word_write(&t,0x84,0x2345,0));W(0x81,64,0);W(0x6f,0xff,0);
        CHECK(!lq_avr_timer1_capture(&t,false,10) && !t.capture && !t.flags);
        CHECK(!lq_avr_timer1_capture(&t,true,11) && t.capture==0x2345 && t.flags==32);
        uint64_t lines=0;CHECK(!lq_avr_timer1_irqs(&t,&lines) && lines==(UINT64_C(1)<<t.irq[4]));
        CHECK(!lq_avr_timer1_read(&t,0x86,11,&v) && v==0x45);W(0x85,0xab,11);
        CHECK(!lq_avr_timer1_read(&t,0x87,11,&v) && v==0xab);
        CHECK(!lq_avr_timer1_accept_irq(&t,t.irq[4],11) && !t.flags);W(0x36,32,11);
        /* Every byte's W1C and mask effects, including reserved flag bits. */
        const unsigned allowed=model?0x2f:0x27,masks[]={1,2,4,8,32};
        for(unsigned flags=0;flags<64;++flags)for(unsigned value=0;value<256;++value){
            t.flags=(uint8_t)(flags&allowed);W(0x36,value,11);CHECK(t.flags==((flags&allowed)&~value));
            W(0x6f,value,11);CHECK(t.mask==(value&allowed));CHECK(!lq_avr_timer1_irqs(&t,&lines));
            uint64_t expected=0;for(unsigned i=0;i<5;++i)if(t.irq[i]<64 && (t.flags&t.mask&masks[i]))expected|=UINT64_C(1)<<t.irq[i];CHECK(lines==expected);
        }
        const LqAvrTimer1 before=t;v=99;
        CHECK(lq_avr_timer1_write(&t,0x80,0x80,100)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
        CHECK(lq_avr_timer1_write(&t,0x81,0x80,100)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
        CHECK(lq_avr_timer1_write(&t,0x81,6,100)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
        CHECK(lq_avr_timer1_write(&t,0x81,0x10,100)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
        CHECK(lq_avr_timer1_read(&t,0x83,100,&v)==-ENOTSUP && v==99 && !memcmp(&t,&before,sizeof(t)));
        CHECK(lq_avr_timer1_read(&t,0x84,10,&v)==-ERANGE && v==99 && !memcmp(&t,&before,sizeof(t)));
        CHECK(lq_avr_timer1_accept_irq(&t,1,100)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
        if(!model)CHECK(lq_avr_timer1_write(&t,0x8c,1,100)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
        /* Both prescalers observe PSRSYNC/TSM at the same accepted edge. */
        CHECK(!lq_avr_timer1_init(&t,name));LqAvrTimer0 a;CHECK(!lq_avr_timer0_init(&a,name));
        W(0x81,3,7);CHECK(!lq_avr_timer0_write(&a,0x45,2,7));W(0x43,0x81,101);CHECK(!lq_avr_timer0_write(&a,0x43,0x81,101));
        CHECK(!lq_avr_timer1_advance(&t,10001) && !lq_avr_timer0_advance(&a,10001) && !t.phase && !a.phase);
        W(0x43,0,10001);CHECK(!lq_avr_timer0_write(&a,0x43,0,10001));unsigned old=t.counter,old0=a.counter;
        CHECK(!lq_avr_timer1_advance(&t,10065) && !lq_avr_timer0_advance(&a,10065) && t.counter==old+1 && a.counter==old0+8 && t.phase==a.phase);
    }
    printf("AVR Timer16: waveformCases=%u wordLatchCases=%u deadlines=%u domainPartitions=%u units=1,3 modes=0..7 channels=2,3 TEMP=independent captures=edge IRQ=native W1C=byte GTCCR=shared failures=atomic\n",waves,latches,deadlines,partitions);return 0;
}
