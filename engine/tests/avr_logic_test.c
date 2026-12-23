/* Truth-table oracle uses arithmetic bit extraction, separately from the
 * interpreter's byte operators. SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768];
static void opcode(unsigned op){flash[0]=(uint8_t)op;flash[1]=(uint8_t)(op/256);}
static unsigned truth(unsigned kind,unsigned a,unsigned b)
{
    unsigned value=0;
    for(unsigned weight=1;weight<256;weight*=2){
        const unsigned x=a/weight%2,y=b/weight%2;
        value+=weight*(kind==0?(x && y):kind==1?(x || y):(x!=y));
    }
    return value;
}
static int verify(const LqAvrPrototype *before,unsigned dest,unsigned value,unsigned flags)
{
    LqAvrPrototype s=*before;uint8_t expected[32];memcpy(expected,s.r,32);expected[dest]=(uint8_t)value;
    unsigned used=99;CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==0);
    CHECK(!memcmp(expected,s.r,32) && s.sreg==flags && used==1 && s.pc==1 && s.cycles==1 && s.instructions==1);
    CHECK(s.sp==before->sp && s.irq_pending==before->irq_pending && s.irq_delay==0 && s.io_events==before->io_events);
    return 0;
}
int main(void)
{
    unsigned register_cases=0,immediate_cases=0,unary_cases=0,alias_cases=0;
    const unsigned ops[]={0x2000,0x2800,0x2400};
    for(unsigned kind=0;kind<3;++kind)for(unsigned a=0;a<256;++a)for(unsigned b=0;b<256;++b){
        const unsigned dest=a%32,source=(dest+1+b%31)%32,value=truth(kind,a,b);
        opcode(ops[kind]|(dest<<4)|(source%16)|((source/16)<<9));
        LqAvrPrototype base={0};for(unsigned i=0;i<32;++i)base.r[i]=(uint8_t)(13*i);
        base.r[dest]=(uint8_t)a;base.r[source]=(uint8_t)b;base.irq_delay=1;base.sp=0x8ff;base.io_events=7;
        for(unsigned flags=0;flags<256;++flags){
            base.sreg=(uint8_t)flags;const unsigned expected=(flags/32)*32+flags%2+(value>=128?20:0)+(value==0?2:0);
            CHECK(!verify(&base,dest,value,expected));++register_cases;
        }
    }
    for(unsigned kind=0;kind<2;++kind)for(unsigned a=0;a<256;++a)for(unsigned k=0;k<256;++k){
        const unsigned dest=16+a%16,value=truth(kind,a,k);
        opcode((kind?0x6000:0x7000)|((k/16)<<8)|((dest-16)<<4)|(k%16));
        LqAvrPrototype base={0};for(unsigned i=0;i<32;++i)base.r[i]=(uint8_t)(11*i);
        base.r[dest]=(uint8_t)a;base.irq_delay=1;
        for(unsigned flags=0;flags<256;++flags){
            base.sreg=(uint8_t)flags;const unsigned expected=(flags/32)*32+flags%2+(value>=128?20:0)+(value==0?2:0);
            CHECK(!verify(&base,dest,value,expected));++immediate_cases;
        }
    }
    for(unsigned swap=0;swap<2;++swap)for(unsigned dest=0;dest<32;++dest)for(unsigned a=0;a<256;++a){
        opcode((swap?0x9402:0x9400)|(dest<<4));
        LqAvrPrototype base={0};for(unsigned i=0;i<32;++i)base.r[i]=(uint8_t)(7*i);
        base.r[dest]=(uint8_t)a;base.irq_delay=1;
        const unsigned value=swap?(a%16)*16+a/16:255-a;
        for(unsigned flags=0;flags<256;++flags){
            base.sreg=(uint8_t)flags;const unsigned expected=swap?flags:(flags/32)*32+1+(value>=128?20:0)+(value==0?2:0);
            CHECK(!verify(&base,dest,value,expected));++unary_cases;
        }
    }
    for(unsigned kind=0;kind<3;++kind)for(unsigned dest=0;dest<32;++dest)for(unsigned source=0;source<32;++source)for(unsigned a=0;a<256;++a){
        opcode(ops[kind]|(dest<<4)|(source%16)|((source/16)<<9));
        LqAvrPrototype base={0};for(unsigned i=0;i<32;++i)base.r[i]=(uint8_t)(i*19+a);
        base.r[dest]=(uint8_t)a;base.sreg=(uint8_t)(a+dest+source);base.irq_delay=1;
        const unsigned value=truth(kind,base.r[dest],base.r[source]);
        const unsigned expected=(base.sreg/32)*32+base.sreg%2+(value>=128?20:0)+(value==0?2:0);
        CHECK(!verify(&base,dest,value,expected));++alias_cases;
    }
    const unsigned samples[]={0x2001,0x2801,0x2401,0x6f0f,0x7f0f,0x9400,0x95f2};
    for(unsigned i=0;i<sizeof(samples)/sizeof(samples[0]);++i){
        opcode(samples[i]);LqAvrPrototype base={0};base.sreg=0xff;base.irq_delay=1;
        unsigned cost=99,used=99;CHECK(!lq_avr_prototype_next_cycles(&base,flash,sizeof(flash),&cost) && cost==1);
        LqAvrPrototype s=base;CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),0,&used)==-EAGAIN && used==99 && !memcmp(&s,&base,sizeof(s)));
        base.cycles=UINT64_MAX;s=base;CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==-ERANGE && used==99 && !memcmp(&s,&base,sizeof(s)));
        base.cycles=0;base.instructions=UINT64_MAX;s=base;CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==-ERANGE && used==99 && !memcmp(&s,&base,sizeof(s)));
    }
    opcode(0x9401);LqAvrPrototype base={0},s=base;unsigned used=99;
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==-ENOTSUP && used==99 && !memcmp(&s,&base,sizeof(s)));
    opcode(0x9400);flash[32766]=flash[0];flash[32767]=flash[1];base.pc=16383;s=base;
    CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used) && s.pc==0 && s.r[0]==255 && used==1);
    printf("AVR logic: registers=%u immediates=%u unary=%u aliases=%u oracle=bitTruth flags=all256 budget=atomic\n",register_cases,immediate_cases,unary_cases,alias_cases);
    return 0;
}
