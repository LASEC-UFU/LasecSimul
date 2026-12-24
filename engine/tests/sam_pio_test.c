/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/sam_pio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static uint32_t rd(LqSamPio *s,uint32_t o){uint32_t v=0;CHECK(lq_sam_pio_read(s,o,4,&v));return v;}
static void wr(LqSamPio *s,uint32_t o,uint32_t v){CHECK(lq_sam_pio_write(s,o,4,v));}
int main(void){
    unsigned drive=0,irq=0;LqSamPio s;
    const LqSamPioConfig config={UINT32_MAX,1,UINT32_MAX,0};
    CHECK(lq_sam_pio_init(&s,config));CHECK(!s.clock && !s.wp);
    CHECK(rd(&s,0x08)==UINT32_MAX && rd(&s,0x68)==0 && rd(&s,0xa8)==0);
    for(unsigned pin=0;pin<32;++pin){const uint32_t b=UINT32_C(1)<<pin;
        for(unsigned high=0;high<2;++high)for(unsigned output=0;output<2;++output)
        for(unsigned multi=0;multi<2;++multi)for(unsigned pull=0;pull<2;++pull){
            lq_sam_pio_reset(&s);wr(&s,high?0x30:0x34,b);wr(&s,output?0x10:0x14,b);
            wr(&s,multi?0x50:0x54,b);wr(&s,pull?0x64:0x60,b);
            const LqSamPioPad p=lq_sam_pio_pad(&s,pin);
            CHECK(p.enabled==(output && !(multi && high)) && p.high==!!high && p.pullup==!!pull);
            CHECK(rd(&s,0x3c)==0); /* Output latch never invents an input. */
            wr(&s,0x38,~b);CHECK(rd(&s,0x38)==(high?b:0));
            wr(&s,0xa0,b);wr(&s,0x38,b);CHECK(rd(&s,0x38)==b);
            wr(&s,0x38,0);CHECK(rd(&s,0x38)==0);wr(&s,0xa4,b);
            wr(&s,0x04,b);CHECK(lq_sam_pio_pad(&s,pin).enabled==(pin==0 && output));
            ++drive;
        }
        /* Any edge, rising, falling, low, high; detection ignores IMR, PSR,
         * OSR and ABSR, but depends on the enabled peripheral clock. */
        for(unsigned mode=0;mode<5;++mode)for(unsigned old=0;old<2;++old)
        for(unsigned now=0;now<2;++now)for(unsigned masked=0;masked<2;++masked){
            lq_sam_pio_reset(&s);lq_sam_pio_clock(&s,true);lq_sam_pio_sample(&s,old?b:0);rd(&s,0x4c);
            wr(&s,0x04,b);wr(&s,0x70,b);wr(&s,0x10,b);
            if(mode){wr(&s,0xb0,b);wr(&s,mode<=2?0xc0:0xc4,b);wr(&s,(mode==1||mode==4)?0xd4:0xd0,b);}
            if(!masked)wr(&s,0x40,b);
            lq_sam_pio_sample(&s,now?b:0);
            const bool detected=mode==0?old!=now:mode==1?!old&&now:mode==2?old&&!now:mode==3?!now:!!now;
            CHECK(lq_sam_pio_irq(&s)==(!masked && detected));
            const uint32_t observed=rd(&s,0x4c)&b;
            CHECK(!!observed==detected);
            CHECK(lq_sam_pio_irq(&s)==(!masked && detected && mode>=3));
            if(mode<3)CHECK(!lq_sam_pio_irq(&s));
            wr(&s,0x44,b);CHECK(!lq_sam_pio_irq(&s));
            lq_sam_pio_clock(&s,false);const uint32_t frozen=rd(&s,0x3c);
            lq_sam_pio_sample(&s,~frozen);CHECK(rd(&s,0x3c)==frozen);
            ++irq;
        }
    }
    const uint32_t protected_offsets[]={0,4,0x10,0x14,0x20,0x24,0x50,0x54,0x60,0x64,0x70,0xa0,0xa4};
    for(unsigned n=0;n<sizeof(protected_offsets)/sizeof(*protected_offsets);++n){
        lq_sam_pio_reset(&s);wr(&s,0xe4,0x50494f01);CHECK(rd(&s,0xe4)==1);
        wr(&s,0xe4,0);CHECK(rd(&s,0xe4)==1);
        LqSamPio before=s;wr(&s,protected_offsets[n],UINT32_MAX);
        const uint32_t violation=rd(&s,0xe8);CHECK(violation==(1|(protected_offsets[n]<<8)) && rd(&s,0xe8)==0);
        CHECK(!memcmp(&s,&before,sizeof(s)));
        wr(&s,0x30,1);CHECK(rd(&s,0x38)==1);wr(&s,0xe4,0x50494f00);CHECK(!rd(&s,0xe4));
    }
    /* Undefined pads are RAZ/WI; no shift-by-32 and invalid accesses atomic. */
    CHECK(lq_sam_pio_init(&s,(LqSamPioConfig){0x0c000000,0,0x0c000000,0}));
    wr(&s,0x10,UINT32_MAX);wr(&s,0x30,UINT32_MAX);CHECK(rd(&s,0x18)==0x0c000000 && rd(&s,0x38)==0x0c000000);
    CHECK(!lq_sam_pio_pad(&s,32).enabled && !lq_sam_pio_pad(&s,31).pullup);
    for(unsigned size=0;size<=8;++size)for(unsigned off=0;off<0x100;++off){
        if(size==4 && !(off&3))continue;
        const LqSamPio before=s;uint32_t value=0xa5a5a5a5;
        CHECK(!lq_sam_pio_read(&s,off,size,&value) && value==0xa5a5a5a5);
        CHECK(!lq_sam_pio_write(&s,off,size,UINT32_MAX) && !memcmp(&before,&s,sizeof(s)));
    }
    const LqSamPio before=s;CHECK(!lq_sam_pio_write(&s,0x20,4,0x0c000000));
    CHECK(!lq_sam_pio_write(&s,0x84,4,1) && !lq_sam_pio_write(&s,0x8c,4,1));
    CHECK(!memcmp(&before,&s,sizeof(s)));
    printf("SAM PIO drive=%u irq=%u wp=13 widths=atomic filters=refused pads=electrical\n",drive,irq);return 0;
}
