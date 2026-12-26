/* Independent signed integer/modulo oracle for all six AVRe multipliers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768],ram[2560];static unsigned cases;
static const unsigned bases[]={0x9c00,0x0200,0x0300,0x0308,0x0380,0x0388};
static void put(unsigned pc,unsigned op){flash[2*pc]=(uint8_t)op;flash[2*pc+1]=(uint8_t)(op>>8);}
static unsigned encode(unsigned kind,unsigned d,unsigned r)
{return bases[kind]|(kind?(d-16)<<4|(r-16):(d<<4)|(r&15)|((r&16)<<5));}
static int check(unsigned model,unsigned kind,unsigned d,unsigned r,unsigned a,unsigned b,unsigned flags)
{
    LqAvrPrototype s;CHECK(!lq_avr_prototype_init(&s,model?"atmega32u4":"atmega328p",ram,model?2560:2048,16383));
    for(unsigned i=0;i<32;++i)s.r[i]=(uint8_t)(i*7+1);
    s.r[d]=(uint8_t)a;s.r[r]=(uint8_t)b;s.sreg=(uint8_t)flags;s.cycles=17;s.instructions=3;s.irq_delay=1;s.io_events=9;
    put(16383,encode(kind,d,r));const LqAvrPrototype before=s;LqAvrPrototype expected=s;
    const int left=kind!=0 && kind!=3 && s.r[d]>127?(int)s.r[d]-256:s.r[d];
    const int right=(kind==1 || kind==4) && s.r[r]>127?(int)s.r[r]-256:s.r[r];
    const int wide=left*right,scaled=wide*(kind>=3?2:1);
    const unsigned result=(unsigned)((scaled%65536+65536)%65536);
    expected.r[0]=(uint8_t)(result%256);expected.r[1]=(uint8_t)(result/256);
    expected.sreg=(uint8_t)(flags-flags%4+(result==0?2:0)+(wide<0 || wide>=32768?1:0));
    expected.pc=0;expected.cycles=19;expected.instructions=4;expected.irq_delay=0;
    unsigned cost=99,used=99;
    CHECK(!lq_avr_prototype_next_cycles(&s,flash,sizeof(flash),&cost) && cost==2 && !memcmp(&s,&before,sizeof(s)));
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==-EAGAIN && used==99 && !memcmp(&s,&before,sizeof(s)));
    CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used) && used==2 && !memcmp(&s,&expected,sizeof(s)));++cases;return 0;
}
int main(void)
{
    const unsigned flags[]={0,1,0xfe,0xff};
    for(unsigned model=0;model<2;++model)for(unsigned kind=0;kind<6;++kind)
    for(unsigned a=0;a<256;++a)for(unsigned b=0;b<256;++b)for(unsigned f=0;f<4;++f)
        if(check(model,kind,kind?17:0,kind?22:1,a,b,flags[f]))return 1;
    for(unsigned kind=0;kind<6;++kind){const unsigned first=kind?16:0,last=kind==0?32:kind==1?32:24;
        for(unsigned d=first;d<last;++d)for(unsigned r=first;r<last;++r)for(unsigned f=0;f<256;++f)
            if(check(0,kind,d,r,17,233,f))return 1;
    }
    for(unsigned n=0;n<2;++n){LqAvrPrototype s={0};s.cycles=n?0:UINT64_MAX-1;s.instructions=n?UINT64_MAX:0;
        put(0,0x9c01);const LqAvrPrototype before=s;unsigned used=99;
        CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used)==-ERANGE && used==99 && !memcmp(&s,&before,sizeof(s)));}
    LqAvrPrototype s;CHECK(!lq_avr_prototype_init(&s,"atmega32u4",ram,sizeof(ram),0));put(0,0x9c01);s.r[0]=128;s.r[1]=255;s.sreg=0x80;s.irq_delay=1;
    CHECK(!lq_avr_prototype_irq(&s,3,true));unsigned used=99;
    CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used) && used==2 && s.instructions==1 && s.pc==1 && s.r[1]==127 && s.r[0]==128 && !s.irq_delay);
    CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),4,&used) && used==4 && s.instructions==1 && s.pc==s.irq_vectors[3]);
    printf("AVR multiply: cases=%u variants=6 allBytes=65536 registerAliases=all SREG=256 cost=2 IRQ=afterRetirement failures=preserved\n",cases);return 0;
}
