/* Integer/sign oracles for comparisons and startup control instructions.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768],ram[2048];
static void put(unsigned pc,unsigned op){flash[2*pc]=(uint8_t)op;flash[2*pc+1]=(uint8_t)(op>>8);}
int main(void){unsigned comparisons=0;
    for(unsigned kind=0;kind<4;++kind)for(unsigned a=0;a<256;++a)for(unsigned b=0;b<256;++b)for(unsigned old=0;old<8;++old){
        const unsigned ops[]={0x1400,0x0400,0x3000,0x4000};
        const unsigned code=kind<2?ops[kind]|(24<<4)|9|0x200:ops[kind]|((b&0xf0)<<4)|(8<<4)|(b&15);
        put(0,code);LqAvrPrototype s={0};s.r[24]=(uint8_t)a;s.r[25]=(uint8_t)b;s.sreg=(uint8_t)((old&3)|((old&4)?0xc0:0));
        const unsigned carry=(kind==1 || kind==3)?old&1:0;
        const int wide=(int)a-(int)b-(int)carry,sw=(a<128?(int)a:(int)a-256)-(b<128?(int)b:(int)b-256)-(int)carry;
        const uint8_t value=(uint8_t)wide;const int n=value>=128,v=sw < -128 || sw>127;
        const unsigned flags=(s.sreg&0xc0)|((a%16<b%16+carry)?32:0)|((n!=v)?16:0)|(v?8:0)|(n?4:0)|((!value && ((kind!=1 && kind!=3)||(old&2)))?2:0)|(wide<0?1:0);
        unsigned used=0;CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used) && s.sreg==flags && s.r[24]==(kind==3?value:a) && s.r[25]==b);++comparisons;
    }
    for(unsigned a=0;a<256;++a)for(unsigned b=0;b<256;++b){put(0,0x2400|(3<<4)|2|0x200);LqAvrPrototype s={0};s.r[3]=(uint8_t)a;s.r[18]=(uint8_t)b;s.sreg=0xff;unsigned used=0;const unsigned value=a^b;
        CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used) && s.r[3]==value && s.sreg==(0xe1|(value>=128?20:0)|(!value?2:0)));}
    for(unsigned target=0;target<16384;++target){
        put(0,0x940c);put(1,target);LqAvrPrototype s={0};unsigned used=0;CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),3,&used) && s.pc==target && used==3);
        put(0,0x940e);s=(LqAvrPrototype){0};s.sram=ram;s.sram_size=sizeof(ram);s.sp=0x8ff;
        CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),4,&used) && s.pc==target && s.sp==0x8fd && ram[2047]==2 && !ram[2046]);
    }
    for(unsigned x=256;x<2304;++x){
        LqAvrPrototype s={0};s.sram=ram;s.sram_size=sizeof(ram);s.r[26]=(uint8_t)x;s.r[27]=(uint8_t)(x>>8);s.r[3]=0x73;put(0,0x923d);unsigned used=0;
        CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used) && ram[x-256]==0x73 && (s.r[26]|((unsigned)s.r[27]<<8))==x+1);
        s.pc=0;s.r[26]=(uint8_t)x;s.r[27]=(uint8_t)(x>>8);put(0,0x904d);CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used) && s.r[4]==0x73);
    }
    LqAvrPrototype s={0};put(0,0x940d);put(1,0);const LqAvrPrototype before=s;unsigned used=77;
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),3,&used)==-ERANGE && used==77 && !memcmp(&s,&before,sizeof(s)));
    printf("AVR startup ISA: comparisons=%u eorPairs=65536 longTargets=16384 indirectAddresses=2048\n",comparisons);return 0;
}
