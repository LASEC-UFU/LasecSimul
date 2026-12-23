/* Decode/alias and independent branch/block oracles.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768];
static void put(unsigned pc,unsigned op){flash[pc*2]=(uint8_t)op;flash[pc*2+1]=(uint8_t)(op>>8);}
int main(void){
    unsigned branches=0,aliases=0;
    const unsigned origins[]={0,63,16383};
    for(unsigned kind=0;kind<2;++kind)for(unsigned flag=0;flag<8;++flag)
      for(unsigned bits=0;bits<256;++bits)for(int k=-64;k<=63;++k)for(unsigned origin=0;origin<3;++origin){
        const unsigned pc=origins[origin],op=(kind?0xf400:0xf000)|((unsigned)(k&127)<<3)|flag;
        put(pc,op);LqAvrPrototype s={0};s.pc=(uint16_t)pc;s.sreg=(uint8_t)bits;
        const unsigned taken=((bits>>flag)&1)==(unsigned)!kind,cost=taken?2:1;
        const uint16_t target=(uint16_t)(((int)pc+1+(taken?k:0)+16384)%16384);
        const LqAvrPrototype before=s;unsigned used=99;
        CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),cost-1,&used)==-EAGAIN && used==99 && !memcmp(&s,&before,sizeof(s)));
        CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),cost,&used) && s.pc==target && s.cycles==cost && s.sreg==bits && used==cost);
        ++branches;
      }
    const unsigned ops[]={0x0c00,0x1c00,0x1800,0x0800};
    for(unsigned kind=0;kind<4;++kind)for(unsigned d=0;d<32;++d)for(unsigned r=0;r<32;++r){
        LqAvrPrototype initial={0};for(unsigned i=0;i<32;++i)initial.r[i]=(uint8_t)(i*7+3);initial.sreg=0xc3;
        put(0,ops[kind]|(d<<4)|(r&15)|((r&16)<<5));
        LqAvrPrototype actual=initial,reference={0};reference.r[3]=initial.r[d];reference.r[18]=initial.r[r];reference.sreg=initial.sreg;
        unsigned used=0;CHECK(!lq_avr_prototype_step(&actual,flash,sizeof(flash),1,&used));
        put(0,ops[kind]|(3<<4)|2|0x200);CHECK(!lq_avr_prototype_step(&reference,flash,sizeof(flash),1,&used));
        CHECK(actual.r[d]==reference.r[3] && actual.sreg==reference.sreg);
        for(unsigned i=0;i<32;++i){if(i!=d)CHECK(actual.r[i]==initial.r[i]);}
        ++aliases;
    }
    memset(flash,0,sizeof(flash));put(0,0xe001);put(1,0x0f10);put(2,0xf7f1);put(3,0xffff);
    LqAvrPrototype full={0};LqAvrPrototypeRun run=lq_avr_prototype_run(&full,flash,sizeof(flash),1000);
    CHECK(run.status==-ENOTSUP && run.cycles==768 && run.instructions==513 && full.pc==3 && !full.r[17] && full.r[16]==1);
    for(unsigned quantum=1;quantum<=19;++quantum){
        LqAvrPrototype split={0};uint64_t cycles=0,instructions=0;unsigned pending=0,turns=0;
        do {pending+=quantum;run=lq_avr_prototype_run(&split,flash,sizeof(flash),pending);pending-=(unsigned)run.cycles;cycles+=run.cycles;instructions+=run.instructions;CHECK(++turns<1000);}while(!run.status);
        CHECK(run.status==-ENOTSUP && cycles==768 && instructions==513 && !memcmp(&split,&full,sizeof(full)));
    }
    LqAvrPrototype s=full;s.pc=0;s.cycles=UINT64_MAX-1;
    run=lq_avr_prototype_run(&s,flash,sizeof(flash),10);CHECK(run.status==-ERANGE && run.cycles==1 && run.instructions==1 && s.pc==1 && s.cycles==UINT64_MAX);
    run=lq_avr_prototype_run(NULL,flash,sizeof(flash),0);CHECK(run.status==-EINVAL && !run.cycles && !run.instructions);
    printf("AVR blocks: branches=%u registerPairs=%u partitions=19 loopCycles=768 loopInstructions=513 lateFailures=accounted\n",branches,aliases);return 0;
}
