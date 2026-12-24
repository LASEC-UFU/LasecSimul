/* Independent IJMP/ICALL target, stack and return oracle.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s model=%u call=%u target=%u pc=%u sp=%u\n",__LINE__,#x,model,call,target,pc,sp);return 1;}}while(0)
static uint8_t flash[32768],ram[2560],saved[2560],expected_ram[2560];
static unsigned cases,returns;
static void put(unsigned pc,unsigned op){flash[2*pc]=(uint8_t)op;flash[2*pc+1]=(uint8_t)(op>>8);}
static int check(unsigned model,unsigned call,unsigned target,unsigned pc,unsigned sp)
{
    LqAvrPrototype s;CHECK(!lq_avr_prototype_init(&s,model?"atmega32u4":"atmega328p",ram,model?2560:2048,(uint16_t)pc));
    for(unsigned i=0;i<32;++i)s.r[i]=(uint8_t)(i*7+3);
    s.r[30]=(uint8_t)target;s.r[31]=(uint8_t)(target>>8);s.sp=(uint16_t)sp;s.sreg=0x75;s.cycles=17;s.instructions=4;s.irq_delay=1;s.io_events=3;
    memcpy(ram,saved,sizeof(ram));memcpy(expected_ram,saved,sizeof(ram));put(pc,call?0x9509:0x9409);
    const LqAvrPrototype before=s;LqAvrPrototype expected=s;unsigned used=99,cost=99;
    const unsigned needed=call?3:2;
    CHECK(!lq_avr_prototype_next_cycles(&s,flash,sizeof(flash),&cost) && cost==needed && !memcmp(&s,&before,sizeof(s)));
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),needed-1,&used)==-EAGAIN && used==99 && !memcmp(&s,&before,sizeof(s)) && !memcmp(ram,saved,sizeof(ram)));
    const unsigned return_pc=(pc+1)%16384;
    const int valid=target<16384 && (!call || (sp>=257 && sp<=255+s.sram_size));
    if(valid){
        expected.pc=(uint16_t)target;expected.cycles+=needed;++expected.instructions;expected.irq_delay=0;
        if(call){expected.sp=(uint16_t)(sp-2);expected_ram[sp-256]=(uint8_t)return_pc;expected_ram[sp-257]=(uint8_t)(return_pc>>8);}
    }
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),needed,&used)==(valid?0:-ERANGE));
    if(!valid)CHECK(!memcmp(&s,&before,sizeof(s)) && used==99 && !memcmp(ram,saved,sizeof(ram)));
    else {
        CHECK(!memcmp(&s,&expected,sizeof(s)) && used==needed && !memcmp(ram,expected_ram,sizeof(ram)));
        if(call){
            put(target,0x9508);CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),4,&used));
            expected.pc=(uint16_t)return_pc;expected.sp=(uint16_t)sp;expected.cycles+=4;++expected.instructions;
            CHECK(used==4 && !memcmp(&s,&expected,sizeof(s)) && !memcmp(ram,expected_ram,sizeof(ram)));++returns;
        }
    }
    ++cases;return 0;
}
static int extra(void)
{
    for(unsigned fault=0;fault<5;++fault){
        LqAvrPrototype s;if(lq_avr_prototype_init(&s,"atmega328p",ram,2048,0))return 1;
        s.r[30]=7;put(0,0x9509);if(fault==0)s.cycles=UINT64_MAX-2;
        if(fault==1)s.instructions=UINT64_MAX;
        if(fault==2)s.sram=flash;
        if(fault==3)s.sram=(uint8_t*)&s;
        if(fault==4){s.sram=NULL;s.sram_size=1;}
        const LqAvrPrototype before=s;memcpy(ram,saved,sizeof(ram));unsigned used=99;
        if(lq_avr_prototype_step(&s,flash,sizeof(flash),3,&used)!=(fault<2?-ERANGE:-EINVAL) || used!=99 ||
           memcmp(&s,&before,sizeof(s)) || memcmp(ram,saved,sizeof(ram)))return 1;
    }
    for(unsigned op=0x9409;op<=0x9509;op+=0x100){
        LqAvrPrototype s={0};s.r[30]=1;s.sram=ram;s.sram_size=sizeof(ram);s.sp=0xaff;unsigned used=99;
        put(0,op+16);const LqAvrPrototype before=s; /* EIJMP/EICALL not in these profiles. */
        if(lq_avr_prototype_step(&s,flash,sizeof(flash),10,&used)!=-ENOTSUP || used!=99 || memcmp(&s,&before,sizeof(s)))return 1;
    }
    memset(flash,0,sizeof(flash));put(0,0xe0e4);put(1,0xe0f0);put(2,0x9509);put(3,0xffff);
    put(4,0xe0e8);put(5,0xe0f0);put(6,0x9509);put(7,0x9508);put(8,0xe61d);put(9,0x9508);
    LqAvrPrototype s;if(lq_avr_prototype_init(&s,"atmega32u4",ram,sizeof(ram),0))return 1;
    const LqAvrPrototypeRun r=lq_avr_prototype_run(&s,flash,sizeof(flash),100);
    return !(r.status==-ENOTSUP && r.instructions==9 && r.cycles==19 && s.pc==3 && s.sp==0xaff && s.r[17]==0x6d);
}
int main(void)
{
    for(unsigned n=0;n<sizeof(saved);++n)saved[n]=(uint8_t)(n*13+7);
    for(unsigned model=0;model<2;++model)for(unsigned call=0;call<2;++call){
        for(unsigned target=0;target<65536;++target)if(check(model,call,target,(target*13)%16384,model?0xaff:0x8ff))return 1;
        for(unsigned sp=0;sp<65536;++sp)if(check(model,call,0x1234,16383,sp))return 1;
    }
    if(extra()){fprintf(stderr,"indirect flow limits/nesting failed\n");return 1;}
    printf("AVR indirect flow: cases=%u returns=%u targets=65536 stackPointers=65536 models=2 PC=wordAddress ICALL=3 IJMP=2 shortBudget=atomic nesting=9insns19cycles\n",cases,returns);return 0;
}
