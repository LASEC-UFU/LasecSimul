/* Own finite interpreter experiment. SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdbool.h>
#include <limits.h>
int lq_avr_prototype_step(LqAvrPrototype *s,const uint8_t *flash,size_t size,unsigned budget,unsigned *used)
{
    if(!s || !flash || !used || size!=32768 || s->pc>=16384)return -EINVAL;
    const unsigned op=flash[2u*s->pc]|((unsigned)flash[2u*s->pc+1]<<8);
    unsigned cost=1,d=(op>>4)&31,r=(op&15)|((op>>5)&16);
    const unsigned family=op&0xfc00;
    const bool arithmetic=family==0x0c00 || family==0x1c00 || family==0x1800 || family==0x0800;
    const bool branch=family==0xf000 || family==0xf400;
    const bool taken=branch && (((s->sreg>>(op&7))&1)==(family==0xf000));
    if(branch)cost=taken?2:1;
    else if((op&0xf000)==0xc000)cost=2;
    else if(op!=0 && (op&0xf000)!=0xe000 && !arithmetic)return -ENOTSUP;
    if(budget<cost)return -EAGAIN;
    if(s->cycles>UINT64_MAX-cost)return -ERANGE;
    LqAvrPrototype next=*s;next.pc=(uint16_t)((s->pc+1)&0x3fff);
    if(branch){
        const int raw=(int)((op>>3)&127),offset=raw>=64?raw-128:raw;
        if(taken)next.pc=(uint16_t)(((int)s->pc+1+offset)&0x3fff);
    }else if((op&0xf000)==0xc000){
        const int offset=(op&0x800)?(int)(op&0xfff)-4096:(int)(op&0xfff);
        next.pc=(uint16_t)(((int)s->pc+1+offset)&0x3fff);
    }else if((op&0xf000)==0xe000)next.r[16+((op>>4)&15)]=(uint8_t)((op&15)|((op>>4)&0xf0));
    else if(arithmetic){
        const unsigned a=s->r[d],b=s->r[r];
        const bool sub=family==0x1800 || family==0x0800;
        const unsigned carry=(family==0x1c00 || family==0x0800)?s->sreg&1:0;
        const uint8_t result=(uint8_t)(sub?a-b-carry:a+b+carry);
        /* Boolean overflow/half-carry expressions use original operands. */
        const bool v=((sub?(a^b):~(a^b))&(a^result)&0x80)!=0;
        const bool n=(result&0x80)!=0;
        const bool h=sub?(a&15)<(b&15)+carry:(a&15)+(b&15)+carry>15;
        const bool c=sub?a<b+carry:a+b+carry>255;
        const bool z=result==0 && (family!=0x0800 || (s->sreg&2));
        next.sreg=(uint8_t)((s->sreg&0xc0)|(h?32:0)|((n!=v)?16:0)|(v?8:0)|(n?4:0)|(z?2:0)|(c?1:0));
        next.r[d]=result;
    }
    next.cycles+=cost;*s=next;*used=cost;return 0;
}
LqAvrPrototypeRun lq_avr_prototype_run(LqAvrPrototype *s,const uint8_t *flash,size_t size,unsigned budget)
{
    LqAvrPrototypeRun out={0,0,0};
    if(!s || !flash || size!=32768 || s->pc>=16384){out.status=-EINVAL;return out;}
    while(out.cycles<budget){
        unsigned used=0;
        const int status=lq_avr_prototype_step(s,flash,size,budget-(unsigned)out.cycles,&used);
        if(status){out.status=status==-EAGAIN?0:status;break;}
        out.cycles+=used;++out.instructions;
    }
    return out;
}
