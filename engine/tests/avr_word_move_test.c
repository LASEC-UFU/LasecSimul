/* Word arithmetic oracle uses signed/unsigned mathematical ranges, not the
 * implementation's sign-bit formula. SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768];
static void opcode(unsigned op){flash[0]=(uint8_t)op;flash[1]=(uint8_t)(op>>8);}
int main(void){unsigned word_cases=0,move_cases=0;
    for(unsigned sub=0;sub<2;++sub)for(unsigned reg=24;reg<=30;reg+=2)for(unsigned k=0;k<64;++k){
        opcode(0x9600|(sub<<8)|(((reg-24)/2)<<4)|((k&0x30)<<2)|(k&15));
        LqAvrPrototype short_step={0},before=short_step;unsigned used=99;
        CHECK(lq_avr_prototype_step(&short_step,flash,sizeof(flash),1,&used)==-EAGAIN && used==99 && !memcmp(&short_step,&before,sizeof(before)));
        for(unsigned a=0;a<65536;++a){
            LqAvrPrototype s={0};s.r[reg]=(uint8_t)a;s.r[reg+1]=(uint8_t)(a>>8);s.sreg=(uint8_t)(a^k);const unsigned preserved=s.sreg&0xe0;
            const int math=sub?(int)a-(int)k:(int)a+(int)k;
            const int signed_a=a<32768?(int)a:(int)a-65536,signed_result=sub?signed_a-(int)k:signed_a+(int)k;
            const uint16_t expected=(uint16_t)math;const bool n=expected>=32768,v=signed_result < -32768 || signed_result>32767;
            const unsigned flags=preserved|((n!=v)?16:0)|(v?8:0)|(n?4:0)|(!expected?2:0)|((math<0 || math>65535)?1:0);
            used=0;CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used));
            CHECK((s.r[reg]|((unsigned)s.r[reg+1]<<8))==expected && s.sreg==flags && used==2 && s.cycles==2 && s.instructions==1 && s.pc==1);
            ++word_cases;
        }
    }
    for(unsigned pair=0;pair<2;++pair)for(unsigned dest=0;dest<32;dest+=pair?2:1)for(unsigned source=0;source<32;source+=pair?2:1){
        opcode(pair?0x0100|((dest/2)<<4)|(source/2):0x2c00|(dest<<4)|(source&15)|((source&16)<<5));
        for(unsigned value=0;value<(pair?65536u:256u);++value){
            LqAvrPrototype s={0};for(unsigned i=0;i<32;++i)s.r[i]=(uint8_t)(i*7);s.r[source]=(uint8_t)value;if(pair)s.r[source+1]=(uint8_t)(value>>8);
            s.sreg=(uint8_t)value;uint8_t expected[32];memcpy(expected,s.r,32);expected[dest]=s.r[source];if(pair)expected[dest+1]=s.r[source+1];
            unsigned used=0;CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used));
            CHECK(!memcmp(expected,s.r,32) && s.sreg==(uint8_t)value && used==1 && s.cycles==1 && s.instructions==1 && s.pc==1);++move_cases;
        }
    }
    printf("AVR word/move: arithmetic=%u moves=%u flags=integerRange budget=atomic overlaps=originalOperands\n",word_cases,move_cases);return 0;
}
