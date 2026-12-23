/* Own finite interpreter experiment. SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdbool.h>
#include <limits.h>
static bool overlap(const void *a,size_t n,const void *b,size_t m)
{const uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;return n && m && (x<=y?y-x<n:x-y<m);}
int lq_avr_prototype_step(LqAvrPrototype *s,const uint8_t *flash,size_t size,unsigned budget,unsigned *used)
{
    if(!s || !flash || !used || size!=32768 || s->pc>=16384)return -EINVAL;
    const unsigned op=flash[2u*s->pc]|((unsigned)flash[2u*s->pc+1]<<8);
    unsigned cost=1,d=(op>>4)&31,r=(op&15)|((op>>5)&16);
    const unsigned family=op&0xfc00;
    const bool arithmetic=family==0x0c00 || family==0x1c00 || family==0x1800 || family==0x0800;
    const bool branch=family==0xf000 || family==0xf400;
    const bool taken=branch && (((s->sreg>>(op&7))&1)==(family==0xf000));
    const unsigned shape=op&0xfe0f;
    const bool direct=shape==0x9000 || shape==0x9200,store=shape==0x9200;
    const bool lpm=op==0x95c8 || shape==0x9004 || shape==0x9005;
    const bool push=shape==0x920f,pop=shape==0x900f,call=(op&0xf000)==0xd000,ret=op==0x9508;
    const bool stack=push || pop || call || ret;
    const bool io=(op&0xf800)==0xb000 || (op&0xf800)==0xb800;
    if(call)cost=3;
    else if(ret)cost=4;
    else if(stack || direct)cost=2;
    else if(io)cost=1;
    else if(lpm)cost=3;
    else if(branch)cost=taken?2:1;
    else if((op&0xf000)==0xc000)cost=2;
    else if(op!=0 && (op&0xf000)!=0xe000 && !arithmetic)return -ENOTSUP;
    if(budget<cost)return -EAGAIN;
    if(s->cycles>UINT64_MAX-cost)return -ERANGE;
    LqAvrPrototype next=*s;next.pc=(uint16_t)((s->pc+1)&0x3fff);
    if(direct || lpm || stack || io){
        if(s->sram_size>0xff00 || (s->sram_size && !s->sram) ||
           overlap(s,sizeof(*s),flash,size) || overlap(s->sram,s->sram_size,flash,size) ||
           overlap(s,sizeof(*s),s->sram,s->sram_size))return -EINVAL;
        if(stack){
            const unsigned count=(call || ret)?2:1;
            const unsigned first=(push || call)?s->sp:(unsigned)s->sp+1;
            const unsigned last=(push || call)?first-(count-1):first+(count-1);
            if(first<256 || last<256 || first-256>=s->sram_size || last-256>=s->sram_size)return -ERANGE;
            if(push || call){
                const unsigned value=call?next.pc:s->r[d];
                s->sram[first-256]=(uint8_t)value;
                if(call)s->sram[last-256]=(uint8_t)(value>>8);
                next.sp=(uint16_t)(s->sp-count);
                if(call){const int offset=(op&0x800)?(int)(op&0xfff)-4096:(int)(op&0xfff);next.pc=(uint16_t)(((int)s->pc+1+offset)&0x3fff);}
            }else {
                if(pop)next.r[d]=s->sram[first-256];
                else {const unsigned target=((unsigned)s->sram[first-256]<<8)|s->sram[last-256];if(target>=16384)return -ERANGE;next.pc=(uint16_t)target;}
                next.sp=(uint16_t)(s->sp+count);
            }
        }else if(lpm){
            const unsigned z=s->r[30]|((unsigned)s->r[31]<<8);
            const bool increment=shape==0x9005;
            if(increment && d>=30)return -ENOTSUP; /* undefined architectural combination */
            if(z>=size)return -ERANGE;
            next.r[op==0x95c8?0:d]=flash[z];
            if(increment){next.r[30]=(uint8_t)(z+1);next.r[31]=(uint8_t)((z+1)>>8);}
        }else {
            if(direct && s->pc==16383)return -ERANGE; /* truncated two-word instruction */
            const unsigned address=io?0x20+((op>>5)&0x30)+(op&15):flash[2u*s->pc+2]|((unsigned)flash[2u*s->pc+3]<<8);
            const bool write=store || (io && (op&0x0800));
            uint8_t *target=NULL;
            if(address<32)target=&next.r[address];
            else if(address==0x5f)target=&next.sreg;
            else if(address==0x5d || address==0x5e){
                const unsigned shift=address==0x5d?0:8;
                if(write)next.sp=(uint16_t)((s->sp&~(0xffu<<shift))|((unsigned)s->r[d]<<shift));
                else next.r[d]=(uint8_t)(s->sp>>shift);
            }
            else if(address<0x100)return -ENOTSUP;
            else if(address-0x100>=s->sram_size)return -ERANGE;
            else target=&s->sram[address-0x100];
            if(target){if(write)*target=s->r[d];else next.r[d]=*target;}
            if(direct)next.pc=(uint16_t)((s->pc+2)&0x3fff);
        }
    }else if(branch){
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
