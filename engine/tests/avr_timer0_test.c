/* Counter/IRQ boundaries independent of host pacing and CPU instruction code.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "timer0.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
#define WRITE(a,v,c) CHECK(!lq_avr_timer0_write(&t,a,(uint8_t)(v),c))
#define READ(a,c,v) CHECK(!lq_avr_timer0_read(&t,a,c,&value) && value==(v))

int main(void){
    const unsigned divisors[]={1,8,64,256,1024},samples[]={0,1,2,255,256,257,1000};
    const unsigned compares[]={0,1,127,254,255};unsigned normal_cases=0,deadlines=0,partitions=0;
    for(unsigned model=0;model<2;++model){const char* name=model?"atmega32u4":"atmega328p";
        for(unsigned d=0;d<5;++d)for(unsigned start=0;start<256;++start)for(unsigned o=0;o<5;++o)for(unsigned n=0;n<7;++n){
            LqAvrTimer0 t;CHECK(!lq_avr_timer0_init(&t,name));const unsigned count=samples[n],ocr=compares[o],div=divisors[d];
            WRITE(0x47,ocr,0);WRITE(0x48,255-ocr,0);WRITE(0x46,start,0);WRITE(0x45,d+1,0);
            const unsigned a=(ocr-start+256)%256+1,b=((255-ocr)-start+256)%256+1;
            const unsigned first_a=a==1?257:a,first_b=b==1?257:b;
            unsigned flags=(count>=256-start?1:0)|(count>=first_a?2:0)|(count>=first_b?4:0);
            uint8_t value=99;READ(0x46,(uint64_t)count*div,(start+count)%256);READ(0x35,(uint64_t)count*div,flags);
            ++normal_cases;
        }
        /* CTC: [0,1,2,3,0], flag A at wrap; a smaller TOP misses until MAX. */
        LqAvrTimer0 t;uint8_t value=99;CHECK(!lq_avr_timer0_init(&t,name));
        WRITE(0x47,3,0);WRITE(0x48,2,0);WRITE(0x44,2,0);WRITE(0x45,1,0);
        READ(0x46,3,3);READ(0x35,3,4);READ(0x46,4,0);READ(0x35,4,6);
        WRITE(0x35,7,4);READ(0x35,4,0);READ(0x46,7,3);WRITE(0x47,1,7);
        READ(0x46,259,255);READ(0x35,259,4);READ(0x46,260,0);READ(0x35,260,5);
        READ(0x46,261,1);READ(0x46,262,0);READ(0x35,262,7);
        /* TCNT equality blocks compare AND CTC clear on exactly the next tick. */
        CHECK(!lq_avr_timer0_init(&t,name));WRITE(0x47,2,0);WRITE(0x44,2,0);WRITE(0x46,2,0);WRITE(0x45,1,0);
        READ(0x46,1,3);READ(0x35,1,0);READ(0x46,254,0);READ(0x46,256,2);READ(0x35,256,5);
        READ(0x46,257,0);READ(0x35,257,7);
        /* Prescaler runs while stopped; selecting /8 at cycle 7 counts at 8. */
        CHECK(!lq_avr_timer0_init(&t,name));WRITE(0x45,2,7);READ(0x46,8,1);WRITE(0x45,0,9);
        WRITE(0x45,2,15);READ(0x46,16,2);
        WRITE(0x43,1,17);READ(0x43,17,0);READ(0x46,24,2);READ(0x46,25,3);
        WRITE(0x43,0x81,26);READ(0x43,100,0x81);READ(0x46,100,3);
        WRITE(0x43,0,100);READ(0x46,107,3);READ(0x46,108,4);
        /* TSM alone does not assert PSRSYNC. */
        WRITE(0x43,0x80,108);READ(0x46,116,5);
        /* Fast PWM: OCR read is buffered value; new comparator at wrap only. */
        CHECK(!lq_avr_timer0_init(&t,name));WRITE(0x47,4,0);WRITE(0x48,2,0);WRITE(0x44,3,0);WRITE(0x45,1,0);
        READ(0x46,3,3);WRITE(0x48,10,3);READ(0x48,3,10);CHECK(t.active[1]==2);
        READ(0x35,255,6);READ(0x46,256,0);READ(0x35,256,7);CHECK(t.active[1]==10);
        WRITE(0x35,7,256);READ(0x35,266,2);READ(0x35,267,6);
        /* Variable TOP fast PWM: period 5 then 3, no immediate truncation. */
        CHECK(!lq_avr_timer0_init(&t,name));WRITE(0x47,4,0);WRITE(0x48,3,0);WRITE(0x44,3,0);WRITE(0x45,9,0);
        READ(0x46,3,3);WRITE(0x47,2,3);READ(0x47,3,2);READ(0x46,4,4);READ(0x35,4,4);
        READ(0x46,5,0);READ(0x35,5,7);CHECK(t.active[0]==2);WRITE(0x35,7,5);
        READ(0x46,7,2);READ(0x35,7,0);READ(0x46,8,0);READ(0x35,8,3);
        /* W1C and vector acknowledgment clear one flag independently of mask. */
        WRITE(0x6e,0xff,8);uint64_t lines=0;CHECK(!lq_avr_timer0_irqs(&t,&lines));
        CHECK(lines==((UINT64_C(1)<<t.irq[0])|(UINT64_C(1)<<t.irq[1])));
        CHECK(!lq_avr_timer0_accept_irq(&t,t.irq[1],8));READ(0x35,8,1);WRITE(0x35,2,8);READ(0x35,8,1);
        CHECK(!lq_avr_timer0_accept_irq(&t,t.irq[0],8));READ(0x35,8,0);
        WRITE(0x6e,0,8);CHECK(!lq_avr_timer0_advance(&t,11));CHECK(!lq_avr_timer0_irqs(&t,&lines) && !lines);READ(0x35,11,3);
        /* Invalid future requests do not consume time; rejected output preserved. */
        const LqAvrTimer0 before=t;
        CHECK(lq_avr_timer0_write(&t,0x44,0x80,100)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
        CHECK(lq_avr_timer0_write(&t,0x44,1,100)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
        CHECK(lq_avr_timer0_write(&t,0x45,6,100)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
        CHECK(lq_avr_timer0_write(&t,0x45,0xc9,100)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
        CHECK(lq_avr_timer0_write(&t,0x43,2,100)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
        CHECK(lq_avr_timer0_accept_irq(&t,0,100)==-ENOTSUP && !memcmp(&t,&before,sizeof(t)));
        value=99;CHECK(lq_avr_timer0_read(&t,0x49,100,&value)==-ENOTSUP && value==99 && !memcmp(&t,&before,sizeof(t)));
        CHECK(lq_avr_timer0_read(&t,0x46,10,&value)==-ERANGE && value==99 && !memcmp(&t,&before,sizeof(t)));
        /* Deadline names the first newly set flag, not a periodic polling tick. */
        const unsigned modes[]={0,2,3,7};
        for(unsigned d=0;d<5;++d)for(unsigned m=0;m<4;++m)for(unsigned start=0;start<256;++start){
            CHECK(!lq_avr_timer0_init(&t,name));WRITE(0x47,127,0);WRITE(0x48,11,0);WRITE(0x46,start,0);
            WRITE(0x44,modes[m]&3,0);WRITE(0x45,(d+1)|((modes[m]&4)<<1),7);
            uint64_t due=0;LqAvrTimer0 snapshot=t;CHECK(!lq_avr_timer0_deadline(&t,&due) && !memcmp(&snapshot,&t,sizeof(t)));
            CHECK(due>7 && due!=UINT64_MAX);CHECK(!lq_avr_timer0_advance(&t,due-1) && !t.flags);
            CHECK(!lq_avr_timer0_advance(&t,due) && t.flags);++deadlines;
        }
        /* Accepted-time partitions must not alter the counter, prescaler,
         * pending buffer, or flags; compare huge leaps with many small slices. */
        for(unsigned d=0;d<5;++d)for(unsigned m=0;m<4;++m)for(unsigned start=0;start<256;++start){
            CHECK(!lq_avr_timer0_init(&t,name));WRITE(0x47,start^127,0);WRITE(0x48,255-start,0);
            WRITE(0x46,start,0);WRITE(0x44,modes[m]&3,0);WRITE(0x45,(d+1)|((modes[m]&4)<<1),7);
            if(modes[m]&1)WRITE(0x47,start^63,7);
            LqAvrTimer0 split=t;
            CHECK(!lq_avr_timer0_advance(&t,UINT64_MAX));
            for(unsigned n=8;n<200;++n)CHECK(!lq_avr_timer0_advance(&split,n));
            CHECK(!lq_avr_timer0_advance(&split,UINT64_C(1000000007)));
            CHECK(!lq_avr_timer0_advance(&split,UINT64_MAX));
            CHECK(!memcmp(&split,&t,sizeof(t)));++partitions;
        }
        /* Huge leaps remain bounded; no 64-bit overflow, wrap, or pulse loop. */
        CHECK(!lq_avr_timer0_init(&t,name));WRITE(0x47,127,0);WRITE(0x45,1,0);
        READ(0x46,UINT64_MAX,255);READ(0x35,UINT64_MAX,7);
        uint64_t due=0;CHECK(!lq_avr_timer0_deadline(&t,&due) && due==UINT64_MAX);
        CHECK(!lq_avr_timer0_init(&t,name));WRITE(0x45,5,UINT64_MAX-3);
        CHECK(!lq_avr_timer0_deadline(&t,&due) && due==UINT64_MAX);READ(0x46,UINT64_MAX,0);
        CHECK(!lq_avr_timer0_init(&t,name));WRITE(0x47,2,0);WRITE(0x44,2,0);WRITE(0x45,1,0);
        READ(0x46,UINT64_MAX,0);READ(0x35,UINT64_MAX,6);
        WRITE(0x35,6,UINT64_MAX);CHECK(!lq_avr_timer0_deadline(&t,&due) && due==UINT64_MAX);
    }
    printf("AVR Timer0: normal=%u deadlines=%u partitions=%u CTC/missedTOP/suppression/prescaler/fastPWM/W1C/IRQ/overflow passed; internal counter slice only\n",normal_cases,deadlines,partitions);
    return 0;
}
