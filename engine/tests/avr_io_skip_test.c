/* Independent SBIC/SBIS truth table, sample and retirement boundaries.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768],ram[2560];
typedef struct {uint8_t value;unsigned reads,address;uint64_t cycle;int error;unsigned writes;uint8_t written;} Bus;
static int read_io(void *opaque,uint16_t address,uint64_t cycle,uint8_t *value)
{Bus* b=opaque;if(b->error)return b->error;++b->reads;b->address=address;b->cycle=cycle;*value=b->value;return 0;}
static int write_io(void *opaque,uint16_t address,uint8_t value,uint64_t cycle)
{Bus* b=opaque;++b->writes;b->written=value;return address==b->address && cycle==b->cycle?0:-EINVAL;}
static void put(unsigned pc,unsigned op){flash[2*pc]=(uint8_t)op;flash[2*pc+1]=(uint8_t)(op>>8);}
int main(void)
{
    const unsigned shapes[]={0xffff,0xe007,0x940c,0x940e,0x9000,0x9200};unsigned cases=0;
    for(unsigned model=0;model<2;++model)for(unsigned set=0;set<2;++set)for(unsigned bit=0;bit<8;++bit)
    for(unsigned value=0;value<256;++value)for(unsigned shape=0;shape<6;++shape){
        Bus bus={0};bus.value=(uint8_t)value;LqAvrPrototype s;
        CHECK(!lq_avr_prototype_init(&s,model?"atmega32u4":"atmega328p",ram,model?2560:2048,16383));
        s.cycles=17;s.instructions=4;s.sreg=0x85;s.irq_delay=1;s.io=(LqAvrPrototypeIo){&bus,read_io,NULL};
        put(16383,(set?0x9b00:0x9900)|(31<<3)|bit);put(0,shapes[shape]);
        const LqAvrPrototype before=s;unsigned used=99,cost=99;
        CHECK(!lq_avr_prototype_next_cycles(&s,flash,sizeof(flash),&cost) && cost==1 && !bus.reads && !memcmp(&s,&before,sizeof(s)));
        CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),0,&used)==-EAGAIN && used==99 && !bus.reads && !memcmp(&s,&before,sizeof(s)));
        CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used) && used==1 && bus.reads==1 && bus.cycle==17 && bus.address==0x3f);
        const unsigned taken=((value>>bit)&1)==set,words=shape<2?1:2;
        CHECK(s.cycles==18 && s.io_events==1 && s.sreg==0x85);
        if(taken){
            CHECK(s.pc==16383 && s.instructions==4 && s.irq_delay==1 && s.skip_cycles==words && s.skip_pc==words);
            const LqAvrPrototype partial=s;cost=99;used=99;
            CHECK(!lq_avr_prototype_next_cycles(&s,flash,sizeof(flash),&cost) && cost==words && !memcmp(&s,&partial,sizeof(s)));
            CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),words-1,&used)==-EAGAIN && used==99 && !memcmp(&s,&partial,sizeof(s)));
            CHECK(!lq_avr_prototype_irq(&s,3,true));bus.value^=255;
            CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),words,&used) && used==words && s.pc==words && s.instructions==5 && !s.irq_delay && !s.skip_cycles && !s.skip_pc);
            CHECK(s.cycles==18+words && bus.reads==1 && s.irq_pending==(UINT64_C(1)<<3));
        }else CHECK(!s.pc && s.instructions==5 && !s.irq_delay && !s.skip_cycles);
        ++cases;
    }
    for(unsigned n=0;n<4;++n){
        Bus bus={0};bus.value=1;bus.error=n==0?-EIO:0;LqAvrPrototype s;
        CHECK(!lq_avr_prototype_init(&s,"atmega32u4",ram,sizeof(ram),0));s.io=(LqAvrPrototypeIo){&bus,read_io,NULL};put(0,0x9b00);put(1,0);
        if(n==1)s.cycles=UINT64_MAX-2;if(n==2)s.instructions=UINT64_MAX;if(n==3)s.io_events=UINT64_MAX;
        const LqAvrPrototype before=s;unsigned used=99;
        CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==(n?-ERANGE:-EIO) && !bus.reads && used==99 && !memcmp(&s,&before,sizeof(s)));
    }
    unsigned bitCases=0;
    for(unsigned model=0;model<2;++model)for(unsigned address=0x20;address<0x40;++address)
    for(unsigned set=0;set<2;++set)for(unsigned bit=0;bit<8;++bit)for(unsigned value=0;value<256;++value){
        Bus bus={0};bus.value=(uint8_t)value;LqAvrPrototype s;
        CHECK(!lq_avr_prototype_init(&s,model?"atmega32u4":"atmega328p",ram,model?2560:2048,0));s.cycles=17;s.sreg=0x75;
        s.io=(LqAvrPrototypeIo){&bus,read_io,write_io};put(0,(set?0x9a00:0x9800)|((address-0x20)<<3)|bit);
        const unsigned valid=address>=0x23 && address<0x23+3*(model?5:3) && (address-0x23)%3!=0;
        const LqAvrPrototype before=s;unsigned used=99,cost=99;
        if(!valid){CHECK(lq_avr_prototype_next_cycles(&s,flash,sizeof(flash),&cost)==-ENOTSUP && cost==99);
            CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used)==-ENOTSUP && used==99 && !bus.reads && !bus.writes && !memcmp(&s,&before,sizeof(s)));continue;}
        CHECK(!lq_avr_prototype_next_cycles(&s,flash,sizeof(flash),&cost) && cost==2 && !bus.reads);
        CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==-EAGAIN && used==99 && !bus.reads);
        CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used) && used==2 && s.cycles==19 && s.instructions==1 && s.pc==1 && s.sreg==0x75);
        CHECK(bus.reads==1 && bus.writes==1 && bus.cycle==18 && bus.address==address && bus.written==(uint8_t)(set?value|(1u<<bit):value&~(1u<<bit)));++bitCases;
    }
    printf("AVR IO skip: cases=%u sample=once cost=1,2,3 PC=wrap IRQ=afterRetirement failure=preserved GPIO-bit-cases=%u other-SFR=refused\n",cases,bitCases);return 0;
}
