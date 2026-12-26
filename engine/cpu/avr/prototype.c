/* Own finite interpreter experiment. SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdbool.h>
#include <limits.h>
#include <string.h>
static const uint16_t vectors328[]={2,4,6,8,10,12,14,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44,46,48,50};
static const uint16_t vectors32u4[]={2,4,6,8,UINT16_MAX,UINT16_MAX,14,UINT16_MAX,18,20,22,24,UINT16_MAX,UINT16_MAX,UINT16_MAX,
    32,34,36,38,40,42,44,46,48,50,52,54,56,58,60,62,64,66,68,70,72,74,76,78,80,82,84};
static const LqAvrPrototypeProfile profiles[]={
    {"atmega328p",32768,2048,0x100,0x8ff,25,vectors328},
    {"atmega32u4",32768,2560,0x100,0xaff,42,vectors32u4},
};
const LqAvrPrototypeProfile *lq_avr_prototype_profile(const char *name)
{if(name)for(unsigned i=0;i<2;++i)if(!strcmp(name,profiles[i].name))return &profiles[i];return NULL;}
static bool overlap(const void *a,size_t n,const void *b,size_t m)
{const uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;return n && m && (x<=y?y-x<n:x-y<m);}
int lq_avr_prototype_init(LqAvrPrototype *s,const char *name,uint8_t *ram,size_t bytes,uint16_t reset_pc)
{
    const LqAvrPrototypeProfile *p=lq_avr_prototype_profile(name);
    if(!s || !p || !ram || bytes!=p->sram_bytes || reset_pc>=p->flash_bytes/2 || overlap(s,sizeof(*s),ram,bytes))return -EINVAL;
    LqAvrPrototype next={0};next.profile=p;next.sram=ram;next.sram_size=bytes;next.sp=p->ram_end;
    next.pc=reset_pc;next.irq_count=p->irq_count;next.irq_vectors=p->irq_vectors;*s=next;return 0;
}
int lq_avr_prototype_reset_cpu(LqAvrPrototype *s,uint16_t reset_pc)
{
    if(!s || (s->profile!=&profiles[0] && s->profile!=&profiles[1]))return -EINVAL;
    const LqAvrPrototypeIo io=s->io;
    const int status=lq_avr_prototype_init(s,s->profile->name,s->sram,s->sram_size,reset_pc);
    if(!status){s->io=io;}
    return status;
}
static bool backing_valid(const LqAvrPrototype *s,const uint8_t *flash,size_t size)
{return s->sram_size<=0xff00 && (!s->sram_size || s->sram) &&
    !overlap(s,sizeof(*s),flash,size) && !overlap(s->sram,s->sram_size,flash,size) &&
    !overlap(s,sizeof(*s),s->sram,s->sram_size);}
static bool data_indirect(unsigned op)
{
    /* AVRe LD/ST X, X+/Y+/Z+, -X/-Y/-Z and LDD/STD Y/Z+q.
     * Bit 9 selects store; q occupies bits 13,11,10,2,1,0. */
    switch(op&0xfc0f){
    case 0x9001:case 0x9002:case 0x9009:case 0x900a:
    case 0x900c:case 0x900d:case 0x900e:return true;
    default:return (op&0xd000)==0x8000;
    }
}
static bool register_skip(unsigned op)
{return (op&0xfc00)==0x1000 || (op&0xfe08)==0xfc00 || (op&0xfe08)==0xfe00;}
static bool io_skip(unsigned op){return (op&0xfd00)==0x9900;}
static bool multiply(unsigned op){return (op&0xfc00)==0x9c00 || (op&0xff00)==0x0200 || (op&0xff00)==0x0300;}
static bool io_bit_write(unsigned op){return (op&0xfd00)==0x9800;}
static bool gpio_latch(const LqAvrPrototype *s,unsigned address)
{
    const unsigned ports=s->profile==&profiles[0]?3:s->profile==&profiles[1]?5:0;
    return address>=0x23 && address<0x23+3*ports && (address-0x23)%3!=0;
}
static unsigned following_words(const LqAvrPrototype *s,const uint8_t *flash)
{
    const unsigned pc=(s->pc+1)&0x3fff,next=flash[2u*pc]|((unsigned)flash[2u*pc+1]<<8);
    return ((next&0xfe0e)==0x940c || (next&0xfe0e)==0x940e ||
        (next&0xfe0f)==0x9000 || (next&0xfe0f)==0x9200)?2:1;
}
static unsigned skipped_words(const LqAvrPrototype *s,const uint8_t *flash,unsigned op)
{
    const unsigned d=(op>>4)&31,r=(op&15)|((op>>5)&16);
    const bool taken=(op&0xfc00)==0x1000?s->r[d]==s->r[r]:
        (((s->r[d]>>(op&7))&1)==((op&0x0200)!=0));
    if(!taken)return 0;
    /* Only the first word is inspected; the skipped instruction is not run. */
    return following_words(s,flash);
}
int lq_avr_prototype_irq(LqAvrPrototype *s,unsigned index,bool pending)
{
    if(!s || !s->irq_vectors || !s->irq_count || s->irq_count>64)return -EINVAL;
    if(overlap(s,sizeof(*s),s->irq_vectors,s->irq_count*sizeof(uint16_t)) ||
       overlap(s->sram,s->sram_size,s->irq_vectors,s->irq_count*sizeof(uint16_t)))return -EINVAL;
    if(index>=s->irq_count || s->irq_vectors[index]>=16384)return -EINVAL;
    if(pending)s->irq_pending|=UINT64_C(1)<<index;else s->irq_pending&=~(UINT64_C(1)<<index);
    return 0;
}
int lq_avr_prototype_next_cycles(const LqAvrPrototype *s,const uint8_t *flash,size_t size,unsigned *out)
{
    if(!s || !flash || !out || size!=32768 || s->pc>=16384)return -EINVAL;
    unsigned cost=1;
    if(s->skip_cycles){if(s->skip_cycles>2 || s->skip_pc>=16384)return -EINVAL;*out=s->skip_cycles;return 0;}
    if(s->irq_pending && (s->sreg&0x80) && !s->irq_delay){*out=4;return 0;}
    const unsigned op=flash[2u*s->pc]|((unsigned)flash[2u*s->pc+1]<<8),family=op&0xfc00,shape=op&0xfe0f,imm=op&0xf000;
    const bool arithmetic=imm==0x5000 || imm==0x4000 || imm==0x3000 || family==0x1400 || family==0x0400 ||
        family==0x0c00 || family==0x1c00 || family==0x1800 || family==0x0800;
    const bool branch=family==0xf000 || family==0xf400;
    const bool move=family==0x2c00 || (op&0xff00)==0x0100;
    const bool logical=family==0x2000 || family==0x2400 || family==0x2800 || imm==0x6000 || imm==0x7000;
    const bool unary_bits=shape==0x9400 || shape==0x9402 || shape==0x9401 || shape==0x9403 || shape==0x940a || shape==0x9405 || shape==0x9406 || shape==0x9407;
    const bool word_math=(op&0xfe00)==0x9600;
    const bool taken=branch && (((s->sreg>>(op&7))&1)==(family==0xf000));
    if(io_bit_write(op)){
        if(!gpio_latch(s,0x20+((op>>3)&31)))return -ENOTSUP;
        cost=2;
    }else if(io_skip(op))cost=1;
    else if(register_skip(op))cost=1+skipped_words(s,flash,op);
    else if((op&0xfe0e)==0x940e || op==0x9508 || op==0x9518)cost=4;
    else if((op&0xf000)==0xd000 || (op&0xfe0e)==0x940c || op==0x9509)cost=3;
    else if(op==0x9409)cost=2;
    else if(shape==0x920f || shape==0x900f || shape==0x9000 || shape==0x9200 || data_indirect(op))cost=2;
    else if((op&0xf800)==0xb000 || (op&0xf800)==0xb800)cost=1;
    else if(op==0x95c8 || shape==0x9004 || shape==0x9005)cost=3;
    else if(word_math || multiply(op))cost=2;
    else if(branch)cost=taken?2:1;
    else if((op&0xf000)==0xc000)cost=2;
    else if(op!=0 && imm!=0xe000 && !arithmetic && !move && !logical && !unary_bits && (op&0xff0f)!=0x9408)return -ENOTSUP;
    *out=cost;return 0;
}
int lq_avr_prototype_step(LqAvrPrototype *s,const uint8_t *flash,size_t size,unsigned budget,unsigned *used)
{
    if(!s || !flash || !used || size!=32768 || s->pc>=16384)return -EINVAL;
    if(s->skip_cycles){
        const unsigned cost=s->skip_cycles;
        if(cost>2 || s->skip_pc>=16384)return -EINVAL;
        if(budget<cost)return -EAGAIN;
        if(s->cycles>UINT64_MAX-cost || s->instructions==UINT64_MAX)return -ERANGE;
        s->pc=s->skip_pc;s->skip_pc=0;s->skip_cycles=0;s->cycles+=cost;++s->instructions;
        if(s->irq_delay)--s->irq_delay;
        *used=cost;return 0;
    }
    if(s->irq_pending && (s->sreg&0x80) && !s->irq_delay){
        if(budget<4)return -EAGAIN;
        if(s->cycles>UINT64_MAX-4)return -ERANGE;
        if(!backing_valid(s,flash,size) || !s->irq_vectors || s->irq_count>64)return -EINVAL;
        if(overlap(s,sizeof(*s),s->irq_vectors,s->irq_count*sizeof(uint16_t)) ||
           overlap(s->sram,s->sram_size,s->irq_vectors,s->irq_count*sizeof(uint16_t)))return -EINVAL;
        unsigned index=0;while(!(s->irq_pending&(UINT64_C(1)<<index)))++index;
        if(index>=s->irq_count || s->irq_vectors[index]>=16384)return -EINVAL;
        if(s->sp<257 || (unsigned)s->sp-256>=s->sram_size)return -ERANGE;
        const uint16_t vector=s->irq_vectors[index];
        s->sram[s->sp-256]=(uint8_t)s->pc;s->sram[s->sp-257]=(uint8_t)(s->pc>>8);
        s->sp-=2;s->pc=vector;s->sreg&=0x7f;
        s->irq_pending&=~(UINT64_C(1)<<index);s->cycles+=4;*used=4;return 0;
    }
    const unsigned op=flash[2u*s->pc]|((unsigned)flash[2u*s->pc+1]<<8);
    unsigned cost=1,d=(op>>4)&31,r=(op&15)|((op>>5)&16);
    const unsigned family=op&0xfc00;
    const unsigned imm_kind=op&0xf000;
    const bool immediate=imm_kind==0x5000 || imm_kind==0x4000 || imm_kind==0x3000;
    const bool logical_immediate=imm_kind==0x6000 || imm_kind==0x7000;
    if(immediate || logical_immediate){d=16+((op>>4)&15);r=(op&15)|((op>>4)&0xf0);}
    const bool compare=family==0x1400 || family==0x0400 || imm_kind==0x3000;
    const bool arithmetic=immediate || compare || family==0x0c00 || family==0x1c00 || family==0x1800 || family==0x0800;
    const bool logical=logical_immediate || family==0x2000 || family==0x2400 || family==0x2800;
    const bool branch=family==0xf000 || family==0xf400;
    const bool taken=branch && (((s->sreg>>(op&7))&1)==(family==0xf000));
    const unsigned shape=op&0xfe0f;
    const bool direct=shape==0x9000 || shape==0x9200,store=shape==0x9200;
    const bool lpm=op==0x95c8 || shape==0x9004 || shape==0x9005;
    const bool reti=op==0x9518,longcall=(op&0xfe0e)==0x940e,longjump=(op&0xfe0e)==0x940c;
    const bool indirect_call=op==0x9509,indirect_jump=op==0x9409;
    const bool push=shape==0x920f,pop=shape==0x900f,call=(op&0xf000)==0xd000 || longcall || indirect_call,ret=op==0x9508 || reti;
    const bool indirect=data_indirect(op);
    const bool stack=push || pop || call || ret;
    const bool io=(op&0xf800)==0xb000 || (op&0xf800)==0xb800;
    const bool status_bit=(op&0xff0f)==0x9408;
    const int decoded=lq_avr_prototype_next_cycles(s,flash,size,&cost);
    if(decoded)return decoded;
    if(budget<cost)return -EAGAIN;
    if(s->cycles>UINT64_MAX-cost || s->instructions==UINT64_MAX)return -ERANGE;
    if(io_bit_write(op)){
        if(!backing_valid(s,flash,size))return -EINVAL;
        if(s->io_events>UINT64_MAX-2)return -ERANGE;
        if(!s->io.read || !s->io.write)return -ENOTSUP;
        const uint16_t address=(uint16_t)(0x20+((op>>3)&31));uint8_t value=0;
        const uint64_t cycle=s->cycles+1;
        int status=s->io.read(s->io.opaque,address,cycle,&value);if(status)return status;
        const unsigned mask=1u<<(op&7);
        value=(uint8_t)((op&0x0200)?value|mask:value&~mask);
        status=s->io.write(s->io.opaque,address,value,cycle);if(status)return status;
        s->cycles+=2;s->io_events+=2;s->pc=(uint16_t)((s->pc+1)&0x3fff);++s->instructions;
        if(s->irq_delay)--s->irq_delay;
        *used=2;return 0;
    }
    if(io_skip(op)){
        if(!backing_valid(s,flash,size))return -EINVAL;
        /* Validate both possible retirement costs before a consuming IO read. */
        if(s->cycles>UINT64_MAX-3 || s->io_events==UINT64_MAX)return -ERANGE;
        if(!s->io.read)return -ENOTSUP;
        const unsigned words=following_words(s,flash);
        uint8_t value=0;
        const int status=s->io.read(s->io.opaque,(uint16_t)(0x20+((op>>3)&31)),s->cycles,&value);
        if(status)return status;
        const bool skip=((value>>(op&7))&1)==((op&0x0200)!=0);
        ++s->cycles;++s->io_events;
        if(skip){s->skip_cycles=(uint8_t)words;s->skip_pc=(uint16_t)((s->pc+1+words)&0x3fff);}
        else {s->pc=(uint16_t)((s->pc+1)&0x3fff);++s->instructions;if(s->irq_delay)--s->irq_delay;}
        *used=1;return 0;
    }
    LqAvrPrototype next=*s;next.pc=(uint16_t)((s->pc+1)&0x3fff);
    if(next.irq_delay)--next.irq_delay;
    unsigned longtarget=0;
    if(indirect_call || indirect_jump){
        longtarget=s->r[30]|((unsigned)s->r[31]<<8); /* Z is a WORD address. */
        if(longtarget>=16384)return -ERANGE; /* outside the finite checked profile */
    }
    if(longcall || longjump){
        if(s->pc==16383)return -ERANGE;
        longtarget=((op&0x1f0)<<13)|((op&1)<<16)|flash[2u*s->pc+2]|((unsigned)flash[2u*s->pc+3]<<8);
        if(longtarget>=16384)return -ERANGE;
        next.pc=(uint16_t)((s->pc+2)&0x3fff);
    }
    if(direct || lpm || stack || io || indirect){
        if(!backing_valid(s,flash,size))return -EINVAL;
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
                if(longcall || indirect_call)next.pc=(uint16_t)longtarget;
                else if(call){const int offset=(op&0x800)?(int)(op&0xfff)-4096:(int)(op&0xfff);next.pc=(uint16_t)(((int)s->pc+1+offset)&0x3fff);}
            }else {
                if(pop)next.r[d]=s->sram[first-256];
                else {const unsigned target=((unsigned)s->sram[first-256]<<8)|s->sram[last-256];if(target>=16384)return -ERANGE;next.pc=(uint16_t)target;}
                next.sp=(uint16_t)(s->sp+count);
                if(reti){next.sreg|=0x80;next.irq_delay=1;}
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
            unsigned address,pointer=0,updated=0;bool post=false;
            if(indirect){
                const bool displaced=(op&0xd000)==0x8000;
                const unsigned mode=op&15;
                pointer=displaced?((op&8)?28:30):mode<=2?30:mode<=10?28:26;
                const unsigned base=s->r[pointer]|((unsigned)s->r[pointer+1]<<8);
                if(displaced){
                    const unsigned q=(op&7)|((op>>7)&0x18)|((op>>8)&0x20);
                    address=(uint16_t)(base+q);
                }else {
                    post=mode==1 || mode==9 || mode==13;
                    const bool pre=mode==2 || mode==10 || mode==14;
                    if((post || pre) && (d==pointer || d==pointer+1))return -ENOTSUP;
                    updated=(uint16_t)(pre?base-1:base+1);
                    address=pre?updated:base;
                    if(pre){next.r[pointer]=(uint8_t)updated;next.r[pointer+1]=(uint8_t)(updated>>8);}
                }
            }else address=io?0x20+((op>>5)&0x30)+(op&15):flash[2u*s->pc+2]|((unsigned)flash[2u*s->pc+3]<<8);
            const bool write=store || (io && (op&0x0800)) || (indirect && (op&0x0200));
            uint8_t *target=NULL;
            if(address<32)target=&next.r[address];
            else if(address==0x5f)target=&next.sreg;
            else if(address==0x5d || address==0x5e){
                const unsigned shift=address==0x5d?0:8;
                if(write)next.sp=(uint16_t)((s->sp&~(0xffu<<shift))|((unsigned)s->r[d]<<shift));
                else next.r[d]=(uint8_t)(s->sp>>shift);
            }
            else if(address<0x100){
                if(next.io_events==UINT64_MAX)return -ERANGE;
                uint8_t value=0;int status;
                const uint64_t cycle=s->cycles+cost-1;
                if(write){if(!s->io.write)return -ENOTSUP;status=s->io.write(s->io.opaque,(uint16_t)address,s->r[d],cycle);}
                else {if(!s->io.read)return -ENOTSUP;status=s->io.read(s->io.opaque,(uint16_t)address,cycle,&value);}
                if(status)return status;
                if(!write)next.r[d]=value;
                ++next.io_events;
            }
            else if(address-0x100>=s->sram_size)return -ERANGE;
            else target=&s->sram[address-0x100];
            if(target){if(write)*target=s->r[d];else next.r[d]=*target;}
            if(post){next.r[pointer]=(uint8_t)updated;next.r[pointer+1]=(uint8_t)(updated>>8);}
            if(direct)next.pc=(uint16_t)((s->pc+2)&0x3fff);
        }
    }else if(multiply(op)){
        const bool plain=(op&0xfc00)==0x9c00,signed_pair=(op&0xff00)==0x0200;
        if(!plain){d=16+((op>>4)&(signed_pair?15:7));r=16+(op&(signed_pair?15:7));}
        const bool signed_d=signed_pair || (!plain && !(op&8)) || (!plain && (op&0x80));
        const bool signed_r=signed_pair || (!plain && (op&0x88)==0x80);
        const int a=signed_d && s->r[d]>=128?(int)s->r[d]-256:s->r[d];
        const int b=signed_r && s->r[r]>=128?(int)s->r[r]-256:s->r[r];
        const uint16_t raw=(uint16_t)(a*b);
        const bool fractional=!plain && !signed_pair && (op&0x88)!=0;
        const uint16_t value=fractional?(uint16_t)((unsigned)raw*2u):raw;
        next.r[0]=(uint8_t)value;next.r[1]=(uint8_t)(value>>8);
        next.sreg=(uint8_t)((s->sreg&0xfc)|(value==0?2:0)|((raw>>15)&1));
    }else if(register_skip(op))next.pc=(uint16_t)((s->pc+1+skipped_words(s,flash,op))&0x3fff);
    else if(longjump || indirect_jump)next.pc=(uint16_t)longtarget;
    else if(family==0x2c00)next.r[d]=s->r[r];
    else if((op&0xff00)==0x0100){
        const unsigned dest=((op>>4)&15)*2,source=(op&15)*2;
        next.r[dest]=s->r[source];next.r[dest+1]=s->r[source+1];
    }else if((op&0xfe00)==0x9600){
        const unsigned dest=24+((op>>4)&3)*2,k=(op&15)|((op>>2)&0x30);
        const unsigned a=s->r[dest]|((unsigned)s->r[dest+1]<<8);
        const bool sub=(op&0x0100)!=0;
        const uint16_t value=(uint16_t)(sub?a-k:a+k);
        const bool n=(value&0x8000)!=0,old_n=(a&0x8000)!=0;
        const bool v=sub?old_n&&!n:!old_n&&n,c=sub?!old_n&&n:old_n&&!n;
        next.r[dest]=(uint8_t)value;next.r[dest+1]=(uint8_t)(value>>8);
        next.sreg=(uint8_t)((s->sreg&0xe0)|((n!=v)?16:0)|(v?8:0)|(n?4:0)|(!value?2:0)|(c?1:0));
    }
    else if(logical){
        const uint8_t a=s->r[d],b=logical_immediate?(uint8_t)r:s->r[r];
        const uint8_t value=(family==0x2000 || imm_kind==0x7000)?(uint8_t)(a&b):
            family==0x2400?(uint8_t)(a^b):(uint8_t)(a|b);
        next.r[d]=value;
        next.sreg=(uint8_t)((s->sreg&0xe1)|(value&0x80?20:0)|(!value?2:0));
    }else if(shape==0x9400){
        const uint8_t value=(uint8_t)~s->r[d];next.r[d]=value;
        next.sreg=(uint8_t)((s->sreg&0xe0)|1|(value&0x80?20:0)|(!value?2:0));
    }else if(shape==0x9402){
        next.r[d]=(uint8_t)((s->r[d]<<4)|(s->r[d]>>4));
    }else if(shape==0x9401){
        const uint8_t a=s->r[d],value=(uint8_t)(0u-a);const bool n=(value&128)!=0,v=value==128;
        next.r[d]=value;next.sreg=(uint8_t)((s->sreg&0xc0)|(((a|value)&8)?32:0)|((n!=v)?16:0)|(v?8:0)|(n?4:0)|(!value?2:0)|(value?1:0));
    }else if(shape==0x9403 || shape==0x940a){
        const uint8_t a=s->r[d],value=(uint8_t)(shape==0x9403?a+1:a-1);
        const bool n=(value&128)!=0,v=shape==0x9403?a==127:a==128;
        next.r[d]=value;next.sreg=(uint8_t)((s->sreg&0xe1)|((n!=v)?16:0)|(v?8:0)|(n?4:0)|(!value?2:0));
    }else if(shape==0x9405 || shape==0x9406 || shape==0x9407){
        const uint8_t a=s->r[d],value=(uint8_t)((a>>1)|(shape==0x9405?(a&128):shape==0x9407?((s->sreg&1)<<7):0));
        const bool n=(value&128)!=0,c=(a&1)!=0,v=n!=c;
        next.r[d]=value;next.sreg=(uint8_t)((s->sreg&0xe0)|((n!=v)?16:0)|(v?8:0)|(n?4:0)|(!value?2:0)|(c?1:0));
    }else if(status_bit){
        const unsigned mask=1u<<((op>>4)&7);
        if(op&0x80)next.sreg=(uint8_t)(s->sreg&~mask);
        else {next.sreg=(uint8_t)(s->sreg|mask);if(mask==0x80)next.irq_delay=1;}
    }else if(branch){
        const int raw=(int)((op>>3)&127),offset=raw>=64?raw-128:raw;
        if(taken)next.pc=(uint16_t)(((int)s->pc+1+offset)&0x3fff);
    }else if((op&0xf000)==0xc000){
        const int offset=(op&0x800)?(int)(op&0xfff)-4096:(int)(op&0xfff);
        next.pc=(uint16_t)(((int)s->pc+1+offset)&0x3fff);
    }else if((op&0xf000)==0xe000)next.r[16+((op>>4)&15)]=(uint8_t)((op&15)|((op>>4)&0xf0));
    else if(arithmetic){
        const unsigned a=s->r[d],b=immediate?r:s->r[r];
        const bool sub=immediate || compare || family==0x1800 || family==0x0800;
        const unsigned carry=(family==0x1c00 || family==0x0800 || family==0x0400 || imm_kind==0x4000)?s->sreg&1:0;
        const uint8_t result=(uint8_t)(sub?a-b-carry:a+b+carry);
        /* Boolean overflow/half-carry expressions use original operands. */
        const bool v=((sub?(a^b):~(a^b))&(a^result)&0x80)!=0;
        const bool n=(result&0x80)!=0;
        const bool h=sub?(a&15)<(b&15)+carry:(a&15)+(b&15)+carry>15;
        const bool c=sub?a<b+carry:a+b+carry>255;
        const bool cumulative=family==0x0800 || family==0x0400 || imm_kind==0x4000;
        const bool z=result==0 && (!cumulative || (s->sreg&2));
        next.sreg=(uint8_t)((s->sreg&0xc0)|(h?32:0)|((n!=v)?16:0)|(v?8:0)|(n?4:0)|(z?2:0)|(c?1:0));
        if(!compare)next.r[d]=result;
    }
    next.cycles+=cost;++next.instructions;*s=next;*used=cost;return 0;
}
LqAvrPrototypeRun lq_avr_prototype_run(LqAvrPrototype *s,const uint8_t *flash,size_t size,unsigned budget)
{
    LqAvrPrototypeRun out={0,0,0,false};
    if(!s || !flash || size!=32768 || s->pc>=16384){out.status=-EINVAL;return out;}
    while(out.cycles<budget){
        unsigned used=0;
        const uint64_t before=s->instructions;
        const uint64_t io_before=s->io_events;
        const int status=lq_avr_prototype_step(s,flash,size,budget-(unsigned)out.cycles,&used);
        if(status){out.status=status==-EAGAIN?0:status;break;}
        out.cycles+=used;out.instructions+=s->instructions-before;
        if(s->io_events!=io_before){out.io=true;break;}
    }
    return out;
}
