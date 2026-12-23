/* Serialized IRQ boundary/latency experiment.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768],ram[2048],saved[2048];static uint16_t vectors[64];
static void put(unsigned pc,unsigned op){flash[pc*2]=(uint8_t)op;flash[pc*2+1]=(uint8_t)(op>>8);}
static LqAvrPrototype cpu(void){LqAvrPrototype s={0};s.sram=ram;s.sram_size=sizeof(ram);s.sp=0x8ff;s.irq_count=64;s.irq_vectors=vectors;return s;}
int main(void){
    for(unsigned i=0;i<64;++i){vectors[i]=(uint16_t)(256+2*i);put(vectors[i],0x9518);}
    unsigned priorities=0;
    for(unsigned a=0;a<64;++a)for(unsigned b=0;b<64;++b){
        LqAvrPrototype s=cpu();s.pc=0x1234;s.sreg=0xad;
        CHECK(!lq_avr_prototype_irq(&s,a,true) && !lq_avr_prototype_irq(&s,b,true));const LqAvrPrototype before=s;memcpy(saved,ram,sizeof(ram));unsigned used=99;
        CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),3,&used)==-EAGAIN && used==99 && !memcmp(&s,&before,sizeof(s)) && !memcmp(ram,saved,sizeof(ram)));
        CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),4,&used));const unsigned selected=a<b?a:b;
        CHECK(s.pc==vectors[selected] && s.sp==0x8fd && s.sreg==0x2d && s.instructions==0 && s.cycles==4 && used==4);
        CHECK(s.irq_pending==(before.irq_pending&~(UINT64_C(1)<<selected)) && ram[2047]==0x34 && ram[2046]==0x12);
        CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),4,&used) && s.pc==0x1234 && s.sp==0x8ff && s.sreg==0xad && s.irq_delay==1 && s.instructions==1);++priorities;
    }
    /* Flags changed by handler code must not be restored automatically. */
    LqAvrPrototype changed=cpu();changed.sreg=0x8d;put(vectors[0],0x94b8);put(vectors[0]+1,0x9518);
    CHECK(!lq_avr_prototype_irq(&changed,0,true));unsigned n=0;
    CHECK(!lq_avr_prototype_step(&changed,flash,sizeof(flash),4,&n));
    CHECK(!lq_avr_prototype_step(&changed,flash,sizeof(flash),1,&n) && changed.sreg==5);
    CHECK(!lq_avr_prototype_step(&changed,flash,sizeof(flash),4,&n) && changed.sreg==0x85);
    put(vectors[0],0x9518);
    put(0,0x9478);put(1,0x9100);put(2,0x100);put(3,0);put(4,0x94f8);put(5,0);
    LqAvrPrototype s=cpu();ram[0]=0x33;CHECK(!lq_avr_prototype_irq(&s,2,true) && !lq_avr_prototype_irq(&s,0,true));
    LqAvrPrototypeRun r=lq_avr_prototype_run(&s,flash,sizeof(flash),2);
    CHECK(!r.status && r.cycles==1 && r.instructions==1 && s.pc==1 && s.irq_delay==1);
    r=lq_avr_prototype_run(&s,flash,sizeof(flash),2);CHECK(!r.status && r.cycles==2 && r.instructions==1 && s.pc==3 && s.r[16]==0x33 && !s.irq_delay);
    r=lq_avr_prototype_run(&s,flash,sizeof(flash),4);CHECK(!r.status && r.cycles==4 && !r.instructions && s.pc==vectors[0]);
    r=lq_avr_prototype_run(&s,flash,sizeof(flash),4);CHECK(!r.status && r.instructions==1 && s.pc==3 && s.irq_delay==1);
    r=lq_avr_prototype_run(&s,flash,sizeof(flash),1);CHECK(!r.status && r.instructions==1 && s.pc==4 && !s.irq_delay);
    r=lq_avr_prototype_run(&s,flash,sizeof(flash),4);CHECK(!r.status && !r.instructions && s.pc==vectors[2]);
    r=lq_avr_prototype_run(&s,flash,sizeof(flash),4);CHECK(!r.status && r.instructions==1 && s.pc==4 && s.irq_delay==1);
    CHECK(!lq_avr_prototype_irq(&s,1,true));r=lq_avr_prototype_run(&s,flash,sizeof(flash),2);
    CHECK(!r.status && r.instructions==2 && s.pc==6 && !(s.sreg&128) && s.irq_pending==(UINT64_C(1)<<1));
    CHECK(!lq_avr_prototype_irq(&s,1,false) && !s.irq_pending);
    for(unsigned flag=0;flag<8;++flag)for(unsigned bits=0;bits<256;++bits){
        s=cpu();s.sreg=(uint8_t)bits;put(0,0x9408|(flag<<4));unsigned used=0;
        CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used) && s.sreg==(bits|(1u<<flag)));
        s.pc=0;put(0,0x9488|(flag<<4));CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used) && s.sreg==(bits&~(1u<<flag)));
    }
    s=cpu();s.sreg=128;s.pc=0x1234;CHECK(!lq_avr_prototype_irq(&s,63,true));s.sp=256;LqAvrPrototype before=s;unsigned used=77;memcpy(saved,ram,sizeof(ram));
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),4,&used)==-ERANGE && used==77 && !memcmp(&s,&before,sizeof(s)) && !memcmp(ram,saved,sizeof(ram)));
    s.sp=0x8ff;s.cycles=UINT64_MAX-3;before=s;CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),4,&used)==-ERANGE && !memcmp(&s,&before,sizeof(s)));
    before=s;CHECK(lq_avr_prototype_irq(&s,64,true)==-EINVAL && !memcmp(&s,&before,sizeof(s)));
    s=cpu();s.irq_vectors=(const uint16_t*)ram;before=s;
    CHECK(lq_avr_prototype_irq(&s,0,true)==-EINVAL && !memcmp(&s,&before,sizeof(s)));
    printf("AVR IRQ: priorityPairs=%u statusPairs=2048 sei=oneInstruction reti=oneInstruction admissionCycles=4 guestRetirement=separate shortBudget=atomic\n",priorities);return 0;
}
