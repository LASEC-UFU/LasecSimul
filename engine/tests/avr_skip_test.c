/* CPSE/SBRC/SBRS truth table and instruction-length/commit oracle.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s op=%04x next=%04x pc=%u\n",__LINE__,#x,op,next,pc);return 1;}}while(0)
static uint8_t flash[32768],ram[2560],saved[2560];
static unsigned long cases;
static void put(unsigned pc,unsigned op){flash[2*pc]=(uint8_t)op;flash[2*pc+1]=(uint8_t)(op>>8);}
static int check(unsigned model,unsigned op,unsigned next,unsigned words,unsigned pc,unsigned d,unsigned a,unsigned r,unsigned b,int bit_condition)
{
    LqAvrPrototype s;CHECK(!lq_avr_prototype_init(&s,model?"atmega32u4":"atmega328p",ram,model?2560:2048,(uint16_t)pc));
    for(unsigned n=0;n<32;++n)s.r[n]=(uint8_t)(n*7+3);
    s.r[d]=(uint8_t)a;s.r[r]=(uint8_t)b;s.sreg=0x75;s.sp=0x777;s.cycles=17;s.instructions=4;s.irq_delay=1;
    s.io_events=3;put(pc,op);put((pc+1)%16384,next);
    const LqAvrPrototype before=s;LqAvrPrototype expected=s;
    const unsigned taken=bit_condition<0?s.r[d]==s.r[r]:(s.r[d]/(1u<<(op%8)))%2==(unsigned)bit_condition;
    const unsigned cost=1+(taken?words:0);
    expected.pc=(uint16_t)((pc+1+(taken?words:0))%16384);expected.cycles+=cost;++expected.instructions;expected.irq_delay=0;
    unsigned used=99,decoded=99;
    CHECK(!lq_avr_prototype_next_cycles(&s,flash,sizeof(flash),&decoded) && decoded==cost && !memcmp(&s,&before,sizeof(s)));
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),cost-1,&used)==-EAGAIN && used==99 && !memcmp(&s,&before,sizeof(s)) && !memcmp(ram,saved,sizeof(ram)));
    CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),cost,&used) && used==cost && !memcmp(&s,&expected,sizeof(s)) && !memcmp(ram,saved,sizeof(ram)));
    ++cases;return 0;
}
int main(void)
{
    for(unsigned n=0;n<sizeof(ram);++n)ram[n]=(uint8_t)(n*13+7);
    memcpy(saved,ram,sizeof(ram));
    const unsigned following[]={0,0xe40a,0x9508,0xffff,0x940c,0x95fd,0x940e,0x95ff,0x9000,0x91f0,0x9200,0x93f0};
    for(unsigned model=0;model<2;++model)for(unsigned n=0;n<12;++n){
        const unsigned length=n<4?1:2;
        for(unsigned a=0;a<256;++a)for(unsigned b=0;b<256;++b)
            if(check(model,0x1000|(17<<4)|9,following[n],length,0,17,a,9,b,-1))return 1;
        for(unsigned d=0;d<32;++d)for(unsigned r=0;r<32;++r)for(unsigned value=0;value<4;++value)
            if(check(model,0x1000|(d<<4)|(r%16)|((r/16)<<9),following[n],length,16382,d,value&1?255:0,r,value&2?255:0,-1))return 1;
        for(unsigned set=0;set<2;++set)for(unsigned reg=0;reg<32;++reg)for(unsigned bit=0;bit<8;++bit)for(unsigned value=0;value<256;++value)
            if(check(model,(set?0xfe00:0xfc00)|(reg<<4)|bit,following[n],length,16383,reg,value,reg,value,(int)set))return 1;
    }
    /* Overflow and IO skip opcodes must have no effects. The latter cannot
     * be planned by this pure decoder and remain explicitly unsupported. */
    for(unsigned n=0;n<5;++n){
        LqAvrPrototype s={0};s.sram=ram;s.sram_size=sizeof(ram);s.cycles=n==0?UINT64_MAX-2:0;s.instructions=n==1?UINT64_MAX:0;
        put(0,n<2?0x1000:n==2?0x9900:n==3?0x9b00:0xfc08);put(1,0x940e);
        const LqAvrPrototype before=s;unsigned used=99;int want=n<2?-ERANGE:-ENOTSUP;
        if(lq_avr_prototype_step(&s,flash,sizeof(flash),3,&used)!=want || used!=99 || memcmp(&s,&before,sizeof(s)) || memcmp(ram,saved,sizeof(ram)))return 1;
    }
    printf("AVR register skip: cases=%lu cpseBytes=65536 registerPairs=1024 bitBytes=256 nextShapes=12 PC=wrap cost=1,2,3 shortBudget=atomic skipped=notRetired ioSkip=refused\n",cases);
    return 0;
}
