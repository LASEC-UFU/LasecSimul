/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/sam_pmc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static uint32_t rd(LqSamPmc *s,uint32_t o){uint32_t v=0;CHECK(lq_sam_pmc_read(s,o,4,&v));return v;}
static void wr(LqSamPmc *s,uint32_t o,uint32_t v){CHECK(lq_sam_pmc_write(s,o,4,v,s->now));}
static void reject(LqSamPmc *s,uint32_t o,uint32_t v){const LqSamPmc before=*s;CHECK(!lq_sam_pmc_write(s,o,4,v,s->now));CHECK(!memcmp(s,&before,sizeof(*s)));}
int main(void){unsigned starts=0,dividers=0,protected=0;
 for(unsigned origin=0;origin<2;++origin)for(unsigned count=0;count<16;++count){
    const uint64_t start=origin?123456789:0;LqSamPmc s;lq_sam_pmc_init_usb(&s,start);
    CHECK(rd(&s,0x1c)==0x10200800 && !rd(&s,0x108) && !rd(&s,8));
    reject(&s,0x1c,0x310000);wr(&s,0x20,0x00370809);CHECK(lq_sam_pmc_advance(&s,start+2000000));
    wr(&s,0x100,0x100);CHECK(rd(&s,0x108)==0x100);reject(&s,0x100,0x20);reject(&s,0x100,0x101);
    wr(&s,0x60,0x40);wr(&s,0x1c,(count<<20)|0x10000);
    CHECK(!lq_sam_pmc_utmi_ready(&s) && !lq_sam_pmc_irq(&s));
    const uint64_t lock=start+2000000+(uint64_t)count*250000;
    CHECK(lq_sam_pmc_deadline(&s)==lock);
    if(count)CHECK(lq_sam_pmc_advance(&s,lock-1) && !lq_sam_pmc_utmi_ready(&s));
    CHECK(lq_sam_pmc_advance(&s,lock) && lq_sam_pmc_utmi_ready(&s) && lq_sam_pmc_irq(&s));
    CHECK(s.hz==4000000 && s.main_hz==4000000 && lq_sam_pmc_deadline(&s)==UINT64_MAX);++starts;
    wr(&s,0,0x20);CHECK(rd(&s,8)==0x20);
    for(unsigned div=1;div<=16;++div){wr(&s,0x38,1|((div-1)<<8));CHECK(lq_sam_pmc_usb_hz(&s)==(480000000%div?0:480000000/div));++dividers;}
    wr(&s,4,0x20);CHECK(!lq_sam_pmc_usb_hz(&s) && !rd(&s,8));
    reject(&s,0x30,3);reject(&s,0x1c,0x1000000);reject(&s,0x38,2);reject(&s,0,0x100);
    wr(&s,0xe4,0x504d4301);
    const uint32_t offsets[]={0,4,0x10,0x14,0x1c,0x20,0x28,0x30,0x38,0x100,0x104};
    for(unsigned i=0;i<sizeof(offsets)/sizeof(offsets[0]);++i){
        const uint32_t uckr=s.uckr,pcsr1=s.pcsr1,scsr=s.scsr;wr(&s,offsets[i],0);CHECK(rd(&s,0xe8)==(1|(offsets[i]<<8)));
        CHECK(s.uckr==uckr && s.pcsr1==pcsr1 && s.scsr==scsr);++protected;
    }
    wr(&s,0xe4,0x504d4300);wr(&s,0x1c,rd(&s,0x1c)&~0x10000u);
    CHECK(!lq_sam_pmc_utmi_ready(&s) && !lq_sam_pmc_irq(&s));wr(&s,0x104,0x100);CHECK(!rd(&s,0x108));
    for(unsigned size=0;size<8;++size)if(size!=4){const LqSamPmc before=s;uint32_t v=123;
        CHECK(!lq_sam_pmc_read(&s,0x1c,size,&v) && v==123);CHECK(!lq_sam_pmc_write(&s,0x1c,size,0,s.now) && !memcmp(&s,&before,sizeof(s)));}
 }
 printf("SAM USB CLOCK starts=%u dividers=%u protected=%u legacy=separate CPU=unchanged UPLL=timed\n",starts,dividers,protected);return 0;
}
