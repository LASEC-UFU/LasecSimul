/* AVRe data addressing oracle, independent of the instruction decoder.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s (model=%u mode=%u base=%u q=%u reg=%u store=%u io=%d)\n",__LINE__,#x,model,mode,base,q,reg,store,io);return 1;}}while(0)
static uint8_t flash[32768],ram[2560],initial[2560],expected_ram[2560];
static unsigned long cases,failures;
typedef struct {unsigned pointer,opcode;int change;} Mode;
static const Mode modes[]={
    {26,0x900c,0},{26,0x900d,1},{26,0x900e,-1},
    {28,0x8008,0},{28,0x9009,1},{28,0x900a,-1},
    {30,0x8000,0},{30,0x9001,1},{30,0x9002,-1}};
typedef struct {unsigned calls,address,value;uint64_t cycle;int fail;} Io;
static int read_io(void *opaque,uint16_t address,uint64_t cycle,uint8_t *value)
{
    Io *p=opaque;*value=0xd3;if(p->fail)return p->fail;
    ++p->calls;p->address=address;p->cycle=cycle;p->value=*value;return 0;
}
static int write_io(void *opaque,uint16_t address,uint8_t value,uint64_t cycle)
{
    Io *p=opaque;if(p->fail)return p->fail;
    ++p->calls;p->address=address;p->cycle=cycle;p->value=value;return 0;
}
static int check(unsigned model,unsigned mode,unsigned base,unsigned q,unsigned reg,unsigned store,int io)
{
    const Mode m=modes[mode];const size_t length=model?2560:2048;
    const unsigned op=m.opcode|(reg<<4)|(store?0x200:0)|
        (q&7)|((q&0x18)<<7)|((q&0x20)<<8);
    LqAvrPrototype s;CHECK(!lq_avr_prototype_init(&s,model?"atmega32u4":"atmega328p",ram,length,16383));
    s.cycles=17;s.instructions=7;s.io_events=4;s.irq_delay=1;s.sreg=0x75;
    for(unsigned n=0;n<32;++n)s.r[n]=(uint8_t)(n*7+3);
    s.r[m.pointer]=(uint8_t)base;s.r[m.pointer+1]=(uint8_t)(base>>8);
    Io context={0};context.fail=io<0?io:0;
    if(io)s.io=(LqAvrPrototypeIo){&context,read_io,write_io};
    flash[32766]=(uint8_t)op;flash[32767]=(uint8_t)(op>>8);
    memcpy(ram,initial,sizeof(ram));memcpy(expected_ram,initial,sizeof(ram));
    const LqAvrPrototype before=s;LqAvrPrototype expected=s;
    const unsigned address=(uint16_t)(base+(m.change<0?-1:(int)q));
    unsigned updated=(uint16_t)(base+m.change);int status=0;uint8_t *target=NULL;
    if(m.change && (reg==m.pointer || reg==m.pointer+1))status=-ENOTSUP;
    else {
        if(m.change<0){expected.r[m.pointer]=(uint8_t)updated;expected.r[m.pointer+1]=(uint8_t)(updated>>8);}
        if(address<32)target=&expected.r[address];
        else if(address==0x5f)target=&expected.sreg;
        else if(address==0x5d || address==0x5e){
            if(store){if(address==0x5d)expected.sp=(uint16_t)((expected.sp&0xff00)|s.r[reg]);
                else expected.sp=(uint16_t)((expected.sp&255)|((unsigned)s.r[reg]<<8));}
            else expected.r[reg]=(uint8_t)(address==0x5d?s.sp:s.sp>>8);
        }else if(address<256){
            status=io?(io<0?io:0):-ENOTSUP;
            if(!status){if(!store)expected.r[reg]=0xd3;++expected.io_events;}
        }else if(address-256>=length)status=-ERANGE;
        else target=&expected_ram[address-256];
        if(!status){
            if(target){if(store)*target=s.r[reg];else expected.r[reg]=*target;}
            if(m.change>0){expected.r[m.pointer]=(uint8_t)updated;expected.r[m.pointer+1]=(uint8_t)(updated>>8);}
        }
    }
    unsigned cost=99,used=99;
    CHECK(!lq_avr_prototype_next_cycles(&s,flash,sizeof(flash),&cost) && cost==2);
    CHECK(!memcmp(&s,&before,sizeof(s)) && !context.calls);
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==-EAGAIN);
    CHECK(!memcmp(&s,&before,sizeof(s)) && !memcmp(ram,initial,sizeof(ram)) && used==99 && !context.calls);
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used)==status);
    if(status){
        CHECK(!memcmp(&s,&before,sizeof(s)) && !memcmp(ram,initial,sizeof(ram)) && used==99 && !context.calls);++failures;
    }else {
        expected.pc=0;expected.cycles=19;expected.instructions=8;expected.irq_delay=0;
        CHECK(!memcmp(&s,&expected,sizeof(s)) && !memcmp(ram,expected_ram,sizeof(ram)) && used==2);
        const unsigned callback=address>=32 && address<256 && !(address>=0x5d && address<=0x5f);
        CHECK(context.calls==callback);
        if(callback)CHECK(context.address==address && context.cycle==18 && context.value==(store?before.r[reg]:0xd3u));
    }
    ++cases;return 0;
}
static int limits(void)
{
    /* All failure paths precede any SRAM/callback side effect. */
    LqAvrPrototype s;Io context={0};unsigned used;
    for(unsigned kind=0;kind<6;++kind){
        if(lq_avr_prototype_init(&s,"atmega328p",ram,2048,0))return 1;
        s.r[26]=0x24;s.io=(LqAvrPrototypeIo){&context,read_io,write_io};
        flash[0]=0x1d;flash[1]=0x92; /* ST X+,r1 */
        if(kind==0)s.cycles=UINT64_MAX-1;
        if(kind==1)s.instructions=UINT64_MAX;
        if(kind==2)s.io_events=UINT64_MAX;
        if(kind==3)s.sram=flash;
        if(kind==4){s.io.write=NULL;}
        if(kind==5){s.r[26]=0;s.r[27]=1;s.sram=(uint8_t*)&s;}
        const LqAvrPrototype before=s;used=99;memcpy(ram,initial,sizeof(ram));
        const int want=kind<3?-ERANGE:(kind==4?-ENOTSUP:-EINVAL);
        if(lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used)!=want ||
           memcmp(&s,&before,sizeof(s)) || memcmp(ram,initial,sizeof(ram)) || used!=99 || context.calls)return 1;
    }
    return 0;
}
int main(void)
{
    for(unsigned n=0;n<sizeof(initial);++n)initial[n]=(uint8_t)(n*13+7);
    /* Every 16-bit pointer, all nine modes, both directions and chip sizes. */
    for(unsigned model=0;model<2;++model)for(unsigned mode=0;mode<9;++mode)
        for(unsigned store=0;store<2;++store)for(unsigned base=0;base<65536;++base)
            if(check(model,mode,base,0,17,store,0))return 1;
    /* Every q bit combination and operand, including pointer overlaps, data
     * aliases, SRAM ends, 16-bit wrap and callback success/failure. */
    const unsigned bases[]={0,1,26,27,28,29,30,31,32,0x24,0x5d,0x5e,0x5f,0xff,0x100,0x8c0,0x8ff,0x900,0xac0,0xaff,0xb00,0xffc0,0xffff};
    for(unsigned model=0;model<2;++model)for(unsigned mode=0;mode<9;++mode)
        for(unsigned store=0;store<2;++store)for(unsigned reg=0;reg<32;++reg)
            for(unsigned q=0;q<(mode==3 || mode==6?64u:1u);++q)
                for(unsigned n=0;n<sizeof(bases)/sizeof(bases[0]);++n)
                    for(int io=-EIO;io<=1;io+=(io<0?EIO:1))
                        if(check(model,mode,bases[n],q,reg,store,io))return 1;
    if(limits()){fprintf(stderr,"indirect limits failed\n");return 1;}
    printf("AVR indirect: cases=%lu refused=%lu pointers=65536 q=64 registers=32 models=2 aliases=registerSPsreg callbacks=lastCycle shortBudget=atomic failures=atomic\n",cases,failures);
    return 0;
}
