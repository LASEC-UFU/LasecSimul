/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/sam_adc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
#define DRDY (UINT32_C(1)<<24)
#define GOVRE (UINT32_C(1)<<25)
static void wr(LqSamAdc *s,uint32_t o,uint32_t v){CHECK(lq_sam_adc_write(s,o,4,v,s->now));}
static uint32_t rd(LqSamAdc *s,uint32_t o){uint32_t v=UINT32_MAX;CHECK(lq_sam_adc_read(s,o,4,&v,s->now));return v;}
static void reject(LqSamAdc *s,uint32_t o,uint32_t v,uint64_t now){const LqSamAdc before=*s;
    CHECK(!lq_sam_adc_write(s,o,4,v,now));CHECK(!memcmp(s,&before,sizeof(*s)));}
static uint64_t ns(unsigned cycles,unsigned div){const uint64_t numerator=(uint64_t)cycles*div*1000000000;
    return numerator/84000000+(numerator%84000000!=0);}
static void init(LqSamAdc *s,uint64_t origin,uint32_t mr){
    CHECK(lq_sam_adc_init(s,origin,3300000));CHECK(lq_sam_adc_clock(s,true,84000000,origin));wr(s,4,mr);
}
int main(void){unsigned conversions=0,sequences=0,protected_count=0;
    const unsigned startup[]={0,8,16,24,64,80,96,112,512,576,640,704,768,832,896,960};
    const uint32_t inputs[]={0,1,330000,825000,1650000,2475000,3299999,3300000,4000000};
    for(unsigned origin=0;origin<2;++origin)for(unsigned bits=10;bits<=12;bits+=2)
    for(unsigned ch=0;ch<15;++ch)for(unsigned i=0;i<9;++i){
        LqSamAdc s;const uint64_t start=origin?123456789:0;
        init(&s,start,0x10020100|(bits==10?16:0)); /* 21 MHz, SUT16, transfer5, track1 */
        CHECK(rd(&s,0x94)==0x100 && rd(&s,0x30)==0 && rd(&s,0x2c)==0);
        wr(&s,0x24,DRDY|(1u<<ch));wr(&s,0x10,1u<<ch);
        CHECK(lq_sam_adc_input_at(&s,ch,inputs[i],start));wr(&s,0,2);
        const uint64_t sample=start+ns(16,4),finish=start+ns(41,4);
        CHECK(lq_sam_adc_deadline(&s)==sample && !lq_sam_adc_irq(&s));
        CHECK(lq_sam_adc_advance(&s,sample-1) && !rd(&s,0x30));
        CHECK(lq_sam_adc_advance(&s,sample) && lq_sam_adc_deadline(&s)==finish);
        /* Input changes after track do not alter this conversion. */
        CHECK(lq_sam_adc_input_at(&s,ch,12345,sample+1));
        CHECK(lq_sam_adc_advance(&s,finish-1) && !rd(&s,0x30));
        CHECK(lq_sam_adc_advance(&s,finish) && lq_sam_adc_irq(&s));
        CHECK(rd(&s,0x30)==(DRDY|(1u<<ch)));
        uint64_t expected=((uint64_t)inputs[i]<<bits)/3300000;const uint32_t maximum=(1u<<bits)-1;
        if(expected>maximum)expected=maximum;
        CHECK(rd(&s,0x20)==expected && !rd(&s,0x30) && !lq_sam_adc_irq(&s));
        CHECK(rd(&s,0x50+4*ch)==expected && lq_sam_adc_deadline(&s)==UINT64_MAX);
        wr(&s,0,2); /* warm conversion has tracking, no repeated startup */
        CHECK(lq_sam_adc_deadline(&s)==finish+ns(1,4));
        CHECK(lq_sam_adc_advance(&s,finish+ns(26,4)));CHECK(rd(&s,0x20)==(((uint64_t)12345<<bits)/3300000));
        ++conversions;
    }
    for(unsigned sut=0;sut<16;++sut)for(unsigned track=0;track<16;++track)
    for(unsigned transfer=0;transfer<4;++transfer){
        LqSamAdc s;init(&s,77,(sut<<16)|(track<<24)|(transfer<<28)|0x100);wr(&s,0x10,0x7fff);
        for(unsigned ch=0;ch<15;++ch)CHECK(lq_sam_adc_input_at(&s,ch,ch*200000,77));
        wr(&s,0,2);unsigned first=startup[sut]>track+1?startup[sut]:track+1;
        const unsigned step=2*transfer+3+20;
        for(unsigned ch=0;ch<15;++ch){
            const uint64_t finish=77+ns(first+(ch+1)*step,4);
            CHECK(lq_sam_adc_advance(&s,finish-1));CHECK(!(rd(&s,0x30)&(1u<<ch)));
            CHECK(lq_sam_adc_advance(&s,finish));CHECK(rd(&s,0x20)==((uint64_t)ch*200000*4096/3300000));
            CHECK(!(rd(&s,0x30)&DRDY));
        }
        CHECK(lq_sam_adc_deadline(&s)==UINT64_MAX);++sequences;
    }
    {
        LqSamAdc s;init(&s,0,0x90000100);wr(&s,8,0x771);wr(&s,0x10,7);wr(&s,0x40,DRDY);
        CHECK(lq_sam_adc_input_at(&s,1,825000,0) && lq_sam_adc_input_at(&s,7,1650000,0));
        wr(&s,0x24,GOVRE|DRDY|0x80);wr(&s,0,2);
        const uint64_t end=s.finish_due[2];CHECK(lq_sam_adc_advance(&s,end));
        CHECK(rd(&s,0x30)==(GOVRE|DRDY|0x82) && lq_sam_adc_irq(&s));
        CHECK(rd(&s,0x30)==(DRDY|0x82));CHECK(rd(&s,0x3c)==0x80 && !rd(&s,0x3c));
        CHECK(rd(&s,0x20)==0x7800 && rd(&s,0x30)==2);CHECK(!lq_sam_adc_irq(&s));
        CHECK(rd(&s,0x54)==1024 && !rd(&s,0x30));
        /* Slot 15 selects an external channel: position mask != channel mask. */
        wr(&s,0x14,0xffff);wr(&s,12,0x70000000);wr(&s,0x10,0x8000);wr(&s,0,2);
        CHECK(lq_sam_adc_advance(&s,s.finish_due[0]) && rd(&s,0x20)==0x7800);++sequences;
    }
    {
        LqSamAdc s;init(&s,9,0x100);wr(&s,0x10,128);wr(&s,0,2);
        const uint64_t due=lq_sam_adc_deadline(&s);reject(&s,4,0,due);reject(&s,0x14,128,due);
        reject(&s,0x120,1,due);reject(&s,0x104,1,due);reject(&s,0x40,1,due);
        LqSamAdc before=s;CHECK(!lq_sam_adc_clock(&s,false,84000000,due) && !memcmp(&s,&before,sizeof(s)));
        CHECK(!lq_sam_adc_clock(&s,true,42000000,due) && !memcmp(&s,&before,sizeof(s)));
        wr(&s,0,2);CHECK(lq_sam_adc_deadline(&s)==due); /* busy START ignored */
        wr(&s,0,1);CHECK(lq_sam_adc_deadline(&s)==UINT64_MAX && !rd(&s,0x30));
        CHECK(s.clock_enabled && s.mck_hz==84000000 && s.reference_uv==3300000);
        wr(&s,0x120,0x202);wr(&s,0x104,0);wr(&s,0x114,0);wr(&s,0x28,UINT32_MAX);
        wr(&s,0xe4,0x41444301);const uint32_t offsets[]={4,8,12,0x10,0x14,0x40,0x44,0x48,0x4c,0x94};
        for(unsigned i=0;i<10;++i){wr(&s,offsets[i],UINT32_MAX);CHECK(rd(&s,0xe8)==(1|(offsets[i]<<8)) && !rd(&s,0xe8));++protected_count;}
        wr(&s,0xe4,0);CHECK(rd(&s,0xe4)==1);wr(&s,0xe4,0x41444300);CHECK(!rd(&s,0xe4));
        const uint32_t modes[]={1,0x20,0x40,0x80,0x800000,0x40000000};
        for(unsigned i=0;i<6;++i)reject(&s,4,modes[i],s.now);
        reject(&s,0x44,1,s.now);reject(&s,0x48,2,s.now);reject(&s,0x4c,1,s.now);reject(&s,0x94,0x110,s.now);
        wr(&s,4,0x100);wr(&s,0x10,0x8000);reject(&s,0,2,s.now);wr(&s,0x14,0xffff);
        for(unsigned size=0;size<8;++size)if(size!=4){
            before=s;uint32_t value=123;CHECK(!lq_sam_adc_read(&s,4,size,&value,s.now) && value==123);
            CHECK(!lq_sam_adc_write(&s,4,size,0,s.now) && !memcmp(&s,&before,sizeof(s)));
        }
        before=s;uint32_t value=123;CHECK(!lq_sam_adc_read(&s,0x34,4,&value,s.now+99) && value==123 && !memcmp(&s,&before,sizeof(s)));
        CHECK(!lq_sam_adc_advance(&s,s.now-1) && !memcmp(&s,&before,sizeof(s)));
        CHECK(!lq_sam_adc_input_at(&s,15,0,s.now) && !memcmp(&s,&before,sizeof(s)));
        CHECK(!lq_sam_adc_init(&s,s.now,0) && !memcmp(&s,&before,sizeof(s)));
    }
    {
        LqSamAdc s;init(&s,UINT64_MAX-10,0x100);wr(&s,0x10,1);reject(&s,0,2,s.now);
        init(&s,0,0);wr(&s,0x10,1);reject(&s,0,2,0); /* 42 MHz exceeds ADC maximum */
        wr(&s,4,0xff00);reject(&s,0,2,0); /* under 1 MHz */
        CHECK(lq_sam_adc_clock(&s,false,84000000,0));wr(&s,4,0x100);reject(&s,0,2,0);
    }
    printf("SAM ADC conversions=%u sequences=%u protected=%u sample=timed resolution=10,12 IRQ=level rollback=exact\n",conversions,sequences,protected_count);return 0;
}
