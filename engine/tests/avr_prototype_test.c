/* Independent integer-range oracle; assertions remain active in Release.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768];
static void put(unsigned pc,unsigned op){flash[pc*2]=(uint8_t)op;flash[pc*2+1]=(uint8_t)(op>>8);}
static int signed_byte(unsigned a){return a<128?(int)a:(int)a-256;}
int main(void){
    unsigned cases=0;
    for(unsigned kind=0;kind<4;++kind)for(unsigned a=0;a<256;++a)for(unsigned b=0;b<256;++b)
      for(unsigned old=0;old<8;++old){
        const unsigned ops[]={0x0c00,0x1c00,0x1800,0x0800};
        /* r3 <- r3 op r18 exercises both register encoding fragments. */
        put(0,ops[kind]|(3<<4)|2|0x200);
        LqAvrPrototype s={0};s.r[3]=(uint8_t)a;s.r[18]=(uint8_t)b;
        s.sreg=(uint8_t)((old&3)|((old&4)?0xc0:0));s.cycles=17;
        const int carry=(kind==1 || kind==3)?old&1:0,sub=kind>=2;
        const int wide=sub?(int)a-(int)b-carry:(int)a+(int)b+carry;
        const int signed_wide=sub?signed_byte(a)-signed_byte(b)-carry:signed_byte(a)+signed_byte(b)+carry;
        const uint8_t value=(uint8_t)wide;
        const int n=value>=128,v=signed_wide < -128 || signed_wide>127;
        const int half=sub?(int)(a%16)-(int)(b%16)-carry<0:(int)(a%16)+(int)(b%16)+carry>15;
        const unsigned flags=(s.sreg&0xc0)|(half?32:0)|((n!=v)?16:0)|(v?8:0)|(n?4:0)|
            ((!value && (kind!=3 || (old&2)))?2:0)|((sub?wide<0:wide>255)?1:0);
        unsigned used=99;CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used));
        CHECK(s.r[3]==value && s.r[18]==b && s.sreg==flags && s.pc==1 && s.cycles==18 && used==1);++cases;
      }
    LqAvrPrototype s={0};unsigned used=99;put(0,0xef0f);CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used) && s.r[16]==255);
    s.pc=0;put(0,0xcfff);LqAvrPrototype before=s;
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==-EAGAIN && !memcmp(&s,&before,sizeof(s)));
    CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used) && s.pc==0 && used==2);
    s.pc=16383;put(s.pc,0);CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used) && s.pc==0);
    put(0,0xffff);before=s;used=99;CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),10,&used)==-ENOTSUP && !memcmp(&s,&before,sizeof(s)) && used==99);
    CHECK(lq_avr_prototype_step(&s,flash,2,10,&used)==-EINVAL && !memcmp(&s,&before,sizeof(s)));
    put(0,0);s.cycles=UINT64_MAX;before=s;CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==-ERANGE && !memcmp(&s,&before,sizeof(s)));
    printf("AVR experiment: exhaustive=%u instructions=7 budget=atomic pc=word14 unsupported=explicit\n",cases);return 0;
}
