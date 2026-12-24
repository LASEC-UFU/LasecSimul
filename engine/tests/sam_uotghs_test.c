/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/sam_uotghs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static uint32_t rd(LqSamUotghs *s,uint32_t o){uint32_t v=0;CHECK(lq_sam_uotghs_read(s,o,4,&v));return v;}
static void wr(LqSamUotghs *s,uint32_t o,uint32_t v){CHECK(lq_sam_uotghs_write(s,o,4,v));}
static void reject(LqSamUotghs *s,uint32_t o,uint32_t v){const LqSamUotghs before=*s;CHECK(!lq_sam_uotghs_write(s,o,4,v));CHECK(!memcmp(s,&before,sizeof(*s)));}
int main(void){unsigned clocks=0,irqs=0;
 for(unsigned p=0;p<2;++p)for(unsigned u=0;u<2;++u)for(unsigned usb48=0;usb48<2;++usb48)
 for(unsigned enabled=0;enabled<2;++enabled)for(unsigned frozen=0;frozen<2;++frozen)for(unsigned low=0;low<2;++low){
    LqSamUotghs s;lq_sam_uotghs_init(&s);CHECK(rd(&s,0x800)==0x03004000 && rd(&s,0x804)==0x400 && rd(&s,0)==0x100 && rd(&s,0x82c)==9);
    lq_sam_uotghs_clock(&s,true,true,true);wr(&s,0x800,0x02009000);wr(&s,0,low?0x500:0x100);
    lq_sam_uotghs_clock(&s,p,u,usb48);wr(&s,0x800,0x02001000|(enabled?0x8000:0)|(frozen?0x4000:0));
    const bool usable=p && u && enabled && !frozen && (!low || usb48);
    CHECK(((rd(&s,0x804)&0x4000)!=0)==usable);CHECK(!lq_sam_uotghs_attached(&s));++clocks;
    reject(&s,0x800,0);reject(&s,0x800,0x02019000);reject(&s,0,0x1100);reject(&s,0,0x300);reject(&s,0,0x900);
    reject(&s,0x100,1);reject(&s,0x400,1);reject(&s,0x300,1);reject(&s,0x18,0x1000);
 }
 LqSamUotghs s;lq_sam_uotghs_init(&s);lq_sam_uotghs_clock(&s,true,true,true);wr(&s,0x800,0x02009003);
 lq_sam_uotghs_vbus(&s,true);CHECK(lq_sam_uotghs_irq(&s) && (rd(&s,0x804)&0x802)==0x802);wr(&s,0x808,2);CHECK(!lq_sam_uotghs_irq(&s));
 wr(&s,0,0);CHECK(lq_sam_uotghs_attached(&s) && rd(&s,0x82c)==10);
 for(unsigned bit=0;bit<7;++bit){const uint32_t mask=1u<<bit;wr(&s,0x18,mask);wr(&s,0xc,mask);CHECK(lq_sam_uotghs_irq(&s));
    wr(&s,8,mask);CHECK(!lq_sam_uotghs_irq(&s));wr(&s,0xc,mask);wr(&s,0x14,mask);CHECK(!lq_sam_uotghs_irq(&s));wr(&s,8,mask);++irqs;}
 wr(&s,0,0x85);CHECK((rd(&s,0)&0xff)==0x85);wr(&s,0,5);CHECK((rd(&s,0)&0xff)==0x85);
 CHECK(lq_sam_uotghs_event(&s,LQ_SAM_USB_RESET) && !(rd(&s,0)&0xff) && (rd(&s,4)&8));wr(&s,8,0x7f);
 CHECK(lq_sam_uotghs_event(&s,LQ_SAM_USB_SOF) && rd(&s,0x20)==8);wr(&s,8,0x7f);
 wr(&s,0x18,16);wr(&s,0x800,0x0200d003);CHECK(lq_sam_uotghs_event(&s,LQ_SAM_USB_WAKEUP) && lq_sam_uotghs_irq(&s));
 wr(&s,8,16);CHECK(lq_sam_uotghs_irq(&s));wr(&s,0x800,0x02009003);wr(&s,8,16);CHECK(!lq_sam_uotghs_irq(&s));
 lq_sam_uotghs_vbus(&s,false);CHECK(!lq_sam_uotghs_attached(&s) && lq_sam_uotghs_irq(&s));wr(&s,0x808,2);CHECK(!lq_sam_uotghs_irq(&s));
 const LqSamUotghs before=s;CHECK(!lq_sam_uotghs_event(&s,LQ_SAM_USB_RESET) && !memcmp(&before,&s,sizeof(s)));
 for(unsigned size=0;size<8;++size)for(unsigned offset=0;offset<0x830;++offset)if(size!=4 || (offset&3)){
    const LqSamUotghs snapshot=s;uint32_t v=123;CHECK(!lq_sam_uotghs_read(&s,offset,size,&v) && v==123);
    CHECK(!lq_sam_uotghs_write(&s,offset,size,0) && !memcmp(&snapshot,&s,sizeof(s)));}
 printf("SAM UOTGHS control clocks=%u IRQs=%u VBUS=external freeze=RO endpoint-host-DMA=refused\n",clocks,irqs);return 0;
}
