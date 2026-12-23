/* Immediate subtraction oracle. SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <stdio.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768];
int main(void){unsigned cases=0;
    for(unsigned reg=16;reg<32;++reg)for(unsigned a=0;a<256;++a)for(unsigned k=0;k<256;++k)for(unsigned old=0;old<8;++old){
        const unsigned opcode=0x5000|((k&0xf0)<<4)|((reg-16)<<4)|(k&15);flash[0]=(uint8_t)opcode;flash[1]=(uint8_t)(opcode>>8);
        LqAvrPrototype s={0};s.r[reg]=(uint8_t)a;s.sreg=(uint8_t)((old&3)|((old&4)?0xc0:0));
        const int wide=(int)a-(int)k,sw=(a<128?(int)a:(int)a-256)-(k<128?(int)k:(int)k-256);
        const uint8_t v=(uint8_t)wide;const int n=v>=128,overflow=sw < -128 || sw>127;
        const unsigned flags=(s.sreg&0xc0)|((a%16<k%16)?32:0)|((n!=overflow)?16:0)|(overflow?8:0)|(n?4:0)|(!v?2:0)|(wide<0?1:0);
        unsigned used=0;CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used) && s.r[reg]==v && s.sreg==flags && s.pc==1 && used==1);++cases;
    }
    printf("AVR SUBI: exhaustive=%u registers=16 flags=integerOracle\n",cases);return 0;
}
