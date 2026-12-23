/* Finite CPU shapes and deterministic reset, not board acceptance.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t ram[2560],saved[2560],flash[32768];
static int reserved(unsigned vector){return vector==5 || vector==6 || vector==8 || vector==13 || vector==14 || vector==15;}
int main(void){
    CHECK(!lq_avr_prototype_profile(NULL) && !lq_avr_prototype_profile("uno") && !lq_avr_prototype_profile("atmega328") && !lq_avr_prototype_profile("ATmega328P"));
    unsigned resets=0,requests=0;
    for(unsigned model=0;model<2;++model){
        const char *name=model?"atmega32u4":"atmega328p";const size_t bytes=model?2560:2048;const unsigned count=model?42:25;
        const LqAvrPrototypeProfile *p=lq_avr_prototype_profile(name);CHECK(p && p->flash_bytes==32768 && p->sram_bytes==bytes && p->sram_base==256 && p->ram_end==255+bytes && p->irq_count==count);
        memset(ram,0x5a,sizeof(ram));memcpy(saved,ram,sizeof(ram));LqAvrPrototype s={0};
        CHECK(!lq_avr_prototype_init(&s,name,ram,bytes,0) && !memcmp(ram,saved,sizeof(ram)) && s.profile==p && s.sp==255+bytes);
        for(unsigned i=0;i<count;++i){
            const int absent=model && reserved(i+1);CHECK(p->irq_vectors[i]==(absent?UINT16_MAX:2*(i+1)));
            const LqAvrPrototype before=s;int status=lq_avr_prototype_irq(&s,i,true);
            if(absent)CHECK(status==-EINVAL && !memcmp(&s,&before,sizeof(s)));
            else {CHECK(!status && s.irq_pending==(UINT64_C(1)<<i));CHECK(!lq_avr_prototype_irq(&s,i,false));}
            ++requests;
        }
        for(unsigned pc=0;pc<16384;++pc){
            memset(s.r,0xa5,sizeof(s.r));s.pc=3;s.sp=257;s.sreg=255;s.irq_pending=7;s.irq_delay=1;s.cycles=123;s.instructions=41;
            CHECK(!lq_avr_prototype_reset_cpu(&s,(uint16_t)pc));
            CHECK(s.pc==pc && s.sp==255+bytes && !s.sreg && !s.irq_pending && !s.irq_delay && !s.cycles && !s.instructions && s.profile==p && s.irq_vectors==p->irq_vectors);
            CHECK(s.sram==ram && s.sram_size==bytes && !memcmp(ram,saved,sizeof(ram)));
            for(unsigned r=0;r<32;++r){CHECK(!s.r[r]);}
            ++resets;
        }
        const LqAvrPrototype before=s;
        CHECK(lq_avr_prototype_reset_cpu(&s,16384)==-EINVAL && !memcmp(&s,&before,sizeof(s)));
        CHECK(lq_avr_prototype_init(&s,name,ram,bytes-1,0)==-EINVAL && !memcmp(&s,&before,sizeof(s)));
        CHECK(lq_avr_prototype_init(&s,name,(uint8_t*)&s,bytes,0)==-EINVAL && !memcmp(&s,&before,sizeof(s)));
        CHECK(!lq_avr_prototype_reset_cpu(&s,0));s.sreg=128;
        CHECK(!lq_avr_prototype_irq(&s,count-1,true));unsigned used=0;
        CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),4,&used) && s.pc==count*2 && s.sp==253+bytes && !s.instructions);
        ram[0]=0xa7;CHECK(!lq_avr_prototype_reset_cpu(&s,0) && ram[0]==0xa7 && s.pc==0 && s.sp==255+bytes && !s.irq_pending);
    }
    LqAvrPrototype s={0},before=s;CHECK(lq_avr_prototype_reset_cpu(&s,0)==-EINVAL && !memcmp(&s,&before,sizeof(s)));
    CHECK(lq_avr_prototype_init(&s,"atmega2560",ram,sizeof(ram),0)==-EINVAL && !memcmp(&s,&before,sizeof(s)));
    printf("AVR profiles: models=2 resetOrigins=%u vectorRequests=%u reserved32u4=6 ram=preserved boot=explicit counters=newEpoch\n",resets,requests);return 0;
}
