/* Independent stack addresses/bytes and nested program oracle.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768],ram[2560],saved[2560];
static void put(unsigned pc,unsigned op){flash[pc*2]=(uint8_t)op;flash[pc*2+1]=(uint8_t)(op>>8);}
int main(void){unsigned cases=0;
    for(unsigned profile=0;profile<2;++profile)for(unsigned kind=0;kind<4;++kind)for(unsigned sp=0;sp<65536;++sp){
        const unsigned ops[]={0x931f,0x911f,0xd005,0x9508},costs[]={2,2,3,4};
        const unsigned length=profile?2560:2048,last=255+length,n=(kind>=2)?2:1;
        const int push=kind==0 || kind==2;
        const int valid=push?(sp>=255+n && sp<=last):(sp>=255 && sp+n<=last);
        memset(ram,0x22,sizeof(ram));memcpy(saved,ram,sizeof(ram));
        LqAvrPrototype s={0};s.sram=ram;s.sram_size=length;s.pc=0x1234;s.sp=(uint16_t)sp;s.r[17]=0x6d;s.sreg=0xa5;put(s.pc,ops[kind]);
        const LqAvrPrototype before=s;unsigned used=99;
        CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),costs[kind]-1,&used)==-EAGAIN && !memcmp(&s,&before,sizeof(s)) && !memcmp(ram,saved,sizeof(ram)) && used==99);
        const int status=lq_avr_prototype_step(&s,flash,sizeof(flash),costs[kind],&used);
        if(!valid)CHECK(status==-ERANGE && !memcmp(&s,&before,sizeof(s)) && !memcmp(ram,saved,sizeof(ram)) && used==99);
        else {CHECK(!status && s.sp==(push?sp-n:sp+n) && s.cycles==costs[kind] && s.sreg==0xa5);
            CHECK(s.pc==(kind==2?0x123a:kind==3?0x2222:0x1235));
            if(kind==0)CHECK(ram[sp-256]==0x6d);
            if(kind==1)CHECK(s.r[17]==0x22);
            if(kind==2)CHECK(ram[sp-256]==0x35 && ram[sp-257]==0x12);
            if(!push)CHECK(!memcmp(ram,saved,sizeof(ram)));
        }++cases;
    }
    /* I/O encoding and independent SP/SREG aliases across all registers. */
    for(unsigned reg=0;reg<32;++reg)for(unsigned addr=0;addr<64;++addr){
        LqAvrPrototype s={0};s.sp=0x7bc;s.sreg=0xa5;s.r[reg]=0x69;
        const unsigned encoding=((addr&0x30)<<5)|(reg<<4)|(addr&15);unsigned used=0;
        put(0,0xb800|encoding);const LqAvrPrototype before=s;int status=lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used);
        if(addr<0x3d){CHECK(status==-ENOTSUP && !memcmp(&s,&before,sizeof(s)));continue;}
        CHECK(!status);if(addr==0x3d)CHECK(s.sp==0x769);else if(addr==0x3e)CHECK(s.sp==0x69bc);else CHECK(s.sreg==0x69);
        s.pc=0;put(0,0xb000|encoding);s.r[reg]=0;CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used) && s.r[reg]==0x69);
    }
    /* Nested RCALL, PUSH, POP and RET; exact manual count: 7 insns/19 cycles. */
    memset(flash,0,sizeof(flash));put(0,0xd003);put(1,0xffff);put(4,0x931f);put(5,0xd002);put(6,0x912f);put(7,0x9508);put(8,0xe70b);put(9,0x9508);
    LqAvrPrototype s={0};s.sram=ram;s.sram_size=sizeof(ram);s.sp=0xaff;s.r[17]=0x6d;
    LqAvrPrototypeRun r=lq_avr_prototype_run(&s,flash,sizeof(flash),100);
    CHECK(r.status==-ENOTSUP && r.instructions==7 && r.cycles==19 && s.pc==1 && s.sp==0xaff && s.r[18]==0x6d && s.r[16]==0x7b);
    printf("AVR stack: pointerCases=%u ioPairs=2048 nestedInstructions=7 nestedCycles=19 bytes=wordReturnLowFirst shortBudget=atomic\n",cases);return 0;
}
