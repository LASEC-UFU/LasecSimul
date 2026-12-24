/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/sam_pmc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static uint32_t rd(LqSamPmc *s,uint32_t o){uint32_t v=0;CHECK(lq_sam_pmc_read(s,o,4,&v));return v;}
static void wr(LqSamPmc *s,uint32_t o,uint32_t v){CHECK(lq_sam_pmc_write(s,o,4,v,s->now));}
static void reject(LqSamPmc *s,uint32_t o,uint32_t v){const LqSamPmc before=*s;CHECK(!lq_sam_pmc_write(s,o,4,v,s->now));CHECK(!memcmp(s,&before,sizeof(*s)));}
static void ready(LqSamPmc *s,uint32_t mask,uint64_t expected){
    const uint64_t end=lq_sam_pmc_deadline(s);CHECK(end==expected);
    CHECK(lq_sam_pmc_advance(s,end-1) && !(rd(s,0x68)&mask));
    CHECK(lq_sam_pmc_advance(s,end) && (rd(s,0x68)&mask)==mask);
    CHECK(lq_sam_pmc_deadline(s)==UINT64_MAX);
}
int main(void){
    unsigned vectors=0;
    for(unsigned origin=0;origin<2;++origin){
        LqSamPmc s;lq_sam_pmc_init(&s,origin?123456789:0);const uint64_t start=s.now;
        CHECK(s.hz==4000000 && rd(&s,0x68)==0x10008 && rd(&s,0x20)==1);
        const LqSamPmc before=s;wr(&s,0x20,0);CHECK(!memcmp(&s,&before,sizeof(s)));
        wr(&s,0x20,0x00370809);CHECK(s.hz==4000000);ready(&s,1,start+2000000);
        wr(&s,0x20,0x01370809);CHECK(s.hz==4000000);ready(&s,0x10000,start+2031250);CHECK(s.hz==12000000);
        wr(&s,0x30,1);ready(&s,8,start+2062500);CHECK(s.hz==12000000);
        wr(&s,0x28,0x200d3f01);ready(&s,2,start+17812500);CHECK(s.hz==12000000 && s.pll_hz==168000000);
        wr(&s,0x30,0x11);ready(&s,8,start+17843750);CHECK(s.hz==6000000);
        wr(&s,0x30,0x12);CHECK(s.hz==6000000);ready(&s,8,start+17875000);CHECK(s.hz==84000000);
        reject(&s,0x28,0x200d3f01);reject(&s,0x20,0x00370809);reject(&s,0x30,2); /* 168 MHz. */
        wr(&s,0x10,15u<<11);CHECK(rd(&s,0x18)==(15u<<11));wr(&s,0x14,1u<<12);CHECK(!(rd(&s,0x18)&(1u<<12)));
        reject(&s,0x10,1);CHECK(!lq_sam_pmc_irq(&s));wr(&s,0x60,8);CHECK(lq_sam_pmc_irq(&s));wr(&s,0x64,8);CHECK(!lq_sam_pmc_irq(&s));
        wr(&s,0xe4,0x504d4301);wr(&s,0x30,0);CHECK(rd(&s,0xe8)==0x3001 && s.hz==84000000);
        wr(&s,0xe4,0);CHECK(rd(&s,0xe4)==1);wr(&s,0xe4,0x504d4300);CHECK(!rd(&s,0xe4) && !rd(&s,0xe8));
        wr(&s,0x30,1);ready(&s,8,start+17906250);CHECK(s.hz==12000000);
        wr(&s,0x28,0x20003f00);CHECK(!(rd(&s,0x68)&2) && !s.pll_hz);
        reject(&s,0x30,3);reject(&s,0x30,2);reject(&s,0x20,0x01370819);reject(&s,0x20,0x00370801);
        reject(&s,0x28,0x000d3f01);reject(&s,0x28,0x27ff3f01);reject(&s,0x40,1);reject(&s,0x1c,0x10000);
        reject(&s,0x28,0x207f3f10); /* 96 MHz output with invalid 750 kHz PLL input. */
        for(unsigned pres=0;pres<8;++pres){static const unsigned divs[]={1,2,4,8,16,32,64,3};
            wr(&s,0x30,1|(pres<<4));const uint64_t end=s.now+31250;ready(&s,8,end);CHECK(s.hz==12000000/divs[pres]);++vectors;
        }
        for(unsigned size=0;size<=8;++size)for(unsigned o=0;o<0x110;++o){
            if(size==4 && !(o&3))continue;
            const LqSamPmc snapshot=s;uint32_t v=123;
            CHECK(!lq_sam_pmc_read(&s,o,size,&v) && v==123);
            CHECK(!lq_sam_pmc_write(&s,o,size,0,s.now) && !memcmp(&snapshot,&s,sizeof(s)));
        }
        const LqSamPmc snapshot=s;CHECK(!lq_sam_pmc_advance(&s,s.now-1) && !memcmp(&snapshot,&s,sizeof(s)));
    }
    printf("SAM PMC startup=2 prescalers=%u clocks=4,12,6,84MHz nominalSlow=32k unsupported=atomic\n",vectors);return 0;
}
