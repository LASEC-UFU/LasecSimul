/* Arithmetic oracle for NEG/INC/DEC/ASR/LSR/ROR, all registers and SREGs.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768];
static void opcode(unsigned word){flash[0]=(uint8_t)word;flash[1]=(uint8_t)(word/256);}
int main(void){
    const unsigned ops[]={0x9401,0x9403,0x940a,0x9405,0x9406,0x9407};unsigned cases=0;
    for(unsigned kind=0;kind<6;++kind)for(unsigned d=0;d<32;++d)for(unsigned a=0;a<256;++a){
        opcode(ops[kind]|(d*16));LqAvrPrototype base={0};for(unsigned i=0;i<32;++i)base.r[i]=(uint8_t)(17*i+3);
        base.r[d]=(uint8_t)a;base.sp=0x8ff;base.io_events=7;base.irq_delay=1;unsigned cost=99;CHECK(!lq_avr_prototype_next_cycles(&base,flash,sizeof(flash),&cost) && cost==1);
        for(unsigned flags=0;flags<256;++flags){
            base.sreg=(uint8_t)flags;LqAvrPrototype s=base;unsigned value=0,carry=flags%2,half=flags/32%2,overflow=0;
            if(kind==0){value=(256-a)%256;carry=a!=0;half=a%16!=0;overflow=a==128;}
            else if(kind==1){value=(a+1)%256;overflow=a==127;}
            else if(kind==2){value=(a+255)%256;overflow=a==128;}
            else {
                const int signed_a=a>=128?(int)a-256:(int)a;
                const int arith=signed_a<0?(signed_a-1)/2:signed_a/2;
                value=kind==3?(unsigned)(arith<0?arith+256:arith):a/2+(kind==5?carry*128:0);
                carry=a%2;overflow=(value>=128)!=(carry!=0);
            }
            const unsigned negative=value>=128,expected=(flags/64)*64+half*32+(negative!=overflow)*16+overflow*8+negative*4+(value==0)*2+carry;
            uint8_t registers[32];memcpy(registers,base.r,32);registers[d]=(uint8_t)value;unsigned used=99;
            CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used));CHECK(used==1 && s.pc==1 && s.cycles==1 && s.instructions==1 && s.sreg==expected);
            CHECK(!memcmp(s.r,registers,32) && s.sp==base.sp && !s.irq_delay && s.io_events==7);++cases;
        }
        LqAvrPrototype s=base;unsigned used=99;CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),0,&used)==-EAGAIN && used==99 && !memcmp(&s,&base,sizeof(s)));
        base.cycles=UINT64_MAX;s=base;CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==-ERANGE && used==99 && !memcmp(&s,&base,sizeof(s)));
        base.cycles=0;base.instructions=UINT64_MAX;s=base;CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==-ERANGE && used==99 && !memcmp(&s,&base,sizeof(s)));
    }
    for(unsigned kind=0;kind<6;++kind){
        opcode(ops[kind]|0x100);flash[32766]=flash[0];flash[32767]=flash[1];LqAvrPrototype s={0};s.pc=16383;s.r[16]=0x80;unsigned used=99;
        CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used) && !s.pc && used==1);
    }
    printf("AVR unary: cases=%u operations=6 registers=32 values=256 flags=256 budget=atomic overflow=atomic PC=wrap\n",cases);return 0;
}
