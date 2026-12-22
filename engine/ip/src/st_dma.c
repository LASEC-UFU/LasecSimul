/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_dma.h"
#include <string.h>
#define EN 1u
#define FE 1u
#define TE 8u
#define HT 16u
#define TC 32u
#define CR_MASK 0x0fefffffu
#define IRQ_MASK 0x1eu
static unsigned psize(const LqStDmaStream *s){return 1u<<((s->cr>>11)&3);}
static unsigned msize(const LqStDmaStream *s){return 1u<<((s->cr>>13)&3);}
static unsigned threshold(const LqStDmaStream *s){return 4*((s->fcr&3)+1);}
static unsigned direction(const LqStDmaStream *s){return (s->cr>>6)&3;}
static bool direct(const LqStDmaStream *s){return !(s->fcr&4);}
static unsigned source_size(const LqStDmaStream *s){return direction(s)==1?msize(s):psize(s);}
static unsigned destination_size(const LqStDmaStream *s){return direction(s)==1?psize(s):msize(s);}
static bool request(const LqStDma *d,unsigned i){return (d->requests[i]&(1u<<((d->stream[i].cr>>25)&7)))!=0;}
static bool rate_valid(uint64_t n,uint64_t d){return n && d && n/d<=1000000000ULL && (n/d!=1000000000ULL || n%d==0);}
static void clear_registers(LqStDma *d){
    memset(d->stream,0,sizeof(d->stream));for(unsigned i=0;i<8;++i)d->stream[i].fcr=1;
}
bool lq_st_dma_init(LqStDma *d,unsigned controller,uint64_t origin,uint64_t num,uint64_t den){
    if(!d || (controller!=1 && controller!=2) || !rate_valid(num,den))return false;
    LqStDma next={0};if(!lq_tick_clock_init(&next.clock,origin,num,den))return false;
    next.controller=controller;clear_registers(&next);*d=next;return true;
}
static bool source_ready(const LqStDma *d,unsigned i){
    const LqStDmaStream *s=&d->stream[i];const unsigned dir=direction(s),size=source_size(s);
    if(!(s->cr&EN) || s->stopping || (direct(s)?s->count!=0:s->count+size>16))return false;
    if(dir==1)return s->loaded<s->reload*psize(s) && (direct(s) || s->draining);
    return s->ndtr && (dir==2?!s->draining:request(d,i));
}
static bool destination_ready(const LqStDma *d,unsigned i){
    const LqStDmaStream *s=&d->stream[i];const unsigned dir=direction(s);
    if(!(s->cr&EN) || !s->count)return false;
    if(dir==1)return !s->stopping && s->count>=psize(s) && request(d,i);
    if(s->count<msize(s) && !s->stopping)return false;
    return dir==2?s->draining:(direct(s) || s->draining || !s->ndtr || s->stopping);
}
static bool pending(const LqStDma *d){
    if(!d->clocked || d->held_reset)return false;
    for(unsigned i=0;i<8;++i)if(source_ready(d,i) || destination_ready(d,i) || ((d->stream[i].cr&EN) && d->stream[i].stopping))return true;
    return false;
}
bool lq_st_dma_deadline(const LqStDma *d,uint64_t *at){
    if(!d || !at)return false;
    if(!pending(d)){*at=UINT64_MAX;return true;}
    return lq_tick_clock_deadline(&d->clock,1,at);
}
static void fail(LqStDmaStream *s){s->flags|=TE;s->cr&=~EN;s->count=0;s->draining=s->stopping=false;}
static void pointers(LqStDmaStream *s){
    const uint32_t memory=(s->cr&(1u<<18)) && (s->cr&(1u<<19))?s->m1ar:s->m0ar;
    s->source=direction(s)==1?memory:s->par;s->destination=direction(s)==1?s->par:memory;
    s->loaded=s->stored=0;s->count=0;s->draining=direction(s)==1 && !direct(s);s->stopping=false;
}
static void complete(LqStDmaStream *s){
    s->flags|=TC;
    if(!s->stopping && (s->cr&((1u<<8)|(1u<<18))) && s->reload){
        if(s->cr&(1u<<18))s->cr^=1u<<19;
        s->ndtr=s->reload;pointers(s);
    }else {s->cr&=~EN;s->draining=s->stopping=false;}
}
static int select_stream(const LqStDma *d,bool memory_port,bool *write){
    int best=-1;unsigned priority=0;
    for(unsigned i=0;i<8;++i){const LqStDmaStream *s=&d->stream[i];
        if(!(s->cr&EN))continue;
        const bool destination=memory_port!=(direction(s)==1);
        const bool ready=destination?destination_ready(d,i):source_ready(d,i);
        const unsigned p=(s->cr>>16)&3;
        if(ready && (best<0 || p>priority)){best=(int)i;priority=p;*write=destination;}
    }return best;
}
static void store(LqStDmaStream *s,unsigned index,LqStDmaBus bus,uint64_t at){
    const unsigned size=destination_size(s),used=s->count<size?s->count:size;uint32_t value=0;
    for(unsigned i=0;i<used;++i)value|=(uint32_t)s->fifo[i]<<(8*i);
    const bool peripheral=direction(s)==1;
    if(!(peripheral?(bus.peripheral_write && bus.peripheral_write(bus.opaque,index,(s->cr>>25)&7,s->destination,size,value,at)):bus.write(bus.opaque,s->destination,size,value,at))){fail(s);return;}
    const uint32_t before=s->stored;s->stored+=used;s->count=(uint8_t)(s->count-used);memmove(s->fifo,s->fifo+used,s->count);
    if(s->cr&(1u<<(peripheral?9:10)))s->destination+=peripheral && (s->cr&(1u<<15))?4:size;
    if(peripheral){--s->ndtr;if(s->count<=threshold(s))s->draining=true;}
    const uint32_t half=(s->reload/2)*psize(s);
    if(half && before<half && s->stored>=half)s->flags|=HT;
    if(!s->count){if(!peripheral)s->draining=false;if(!s->ndtr || s->stopping)complete(s);}
}
static void load(LqStDmaStream *s,unsigned index,LqStDmaBus bus,uint64_t at){
    const unsigned size=source_size(s);uint32_t value=0;const bool peripheral=direction(s)==0;
    if(!(peripheral?(bus.peripheral_read && bus.peripheral_read(bus.opaque,index,(s->cr>>25)&7,s->source,size,&value,at)):bus.read(bus.opaque,s->source,size,&value,at))){fail(s);return;}
    for(unsigned i=0;i<size;++i)s->fifo[s->count+i]=(uint8_t)(value>>(8*i));
    s->count=(uint8_t)(s->count+size);s->loaded+=size;
    if(direction(s)!=1)--s->ndtr;
    if(s->cr&(1u<<(direction(s)==1?10:9)))s->source+=direction(s)!=1 && (s->cr&(1u<<15))?4:size;
    if(direction(s)==1){if(s->count==16 || s->loaded==s->reload*psize(s))s->draining=false;}
    else if(s->count>=threshold(s) || !s->ndtr)s->draining=true;
}
bool lq_st_dma_advance(LqStDma *d,uint64_t now,LqStDmaBus bus){
    if(!d)return false;
    uint64_t due;if(!lq_st_dma_deadline(d,&due) || (due!=UINT64_MAX && now>due))return false;
    LqTickClock clock=d->clock;uint64_t ticks;
    if(!lq_tick_clock_advance(&clock,now,&ticks))return false;
    const bool work=due!=UINT64_MAX && now==due;
    if(work && (!bus.read || !bus.write || ticks!=1))return false;
    d->clock=clock;
    if(work){
        bool mem_write=false,per_write=false;const int mem=select_stream(d,true,&mem_write),per=select_stream(d,false,&per_write);
        if(mem>=0 && mem_write)store(&d->stream[mem],(unsigned)mem,bus,now);
        if(per>=0 && per_write)store(&d->stream[per],(unsigned)per,bus,now);
        if(mem>=0 && !mem_write && (d->stream[mem].cr&EN))load(&d->stream[mem],(unsigned)mem,bus,now);
        if(per>=0 && !per_write && (d->stream[per].cr&EN))load(&d->stream[per],(unsigned)per,bus,now);
        for(unsigned i=0;i<8;++i){LqStDmaStream *s=&d->stream[i];if((s->cr&EN) && s->stopping && !s->count)complete(s);}
    }return true;
}
bool lq_st_dma_clock(LqStDma *d,uint64_t now,uint64_t num,uint64_t den,bool gate,bool reset){
    if(!d || !rate_valid(num,den))return false;
    uint64_t due;if(!lq_st_dma_deadline(d,&due) || (due!=UINT64_MAX && now>=due))return false;
    LqStDma next=*d;uint64_t ticks;
    if(!lq_tick_clock_rate(&next.clock,now,num,den,&ticks))return false;
    if(reset)clear_registers(&next);
    next.clocked=gate;next.held_reset=reset;*d=next;return true;
}
static unsigned flag_shift(unsigned stream){static const unsigned shift[]={0,6,16,22};return shift[stream%4];}
bool lq_st_dma_read(const LqStDma *d,uint32_t offset,uint32_t *out){
    if(!d || !out || offset%4 || offset>=0xd0)return false;
    uint32_t value=0;
    if(!d->clocked || d->held_reset){*out=0;return true;}
    if(offset<8){const unsigned first=offset?4:0;for(unsigned i=first;i<first+4;++i)value|=(uint32_t)d->stream[i].flags<<flag_shift(i);}
    else if(offset>=16){const LqStDmaStream *s=&d->stream[(offset-16)/24];
        switch((offset-16)%24){case 0:value=s->cr;break;case 4:value=s->ndtr;break;case 8:value=s->par;break;case 12:value=s->m0ar;break;case 16:value=s->m1ar;break;
        case 20:value=s->fcr|((s->count==0?4u:s->count==16?5u:s->count/4)<<3);break;default:return false;}
    }*out=value;return true;
}
static bool supported(uint32_t cr){
    /* Configuration-only writes may select DIR=0 while assembling M2M. */
    return !(cr&~CR_MASK) && !(cr&((3u<<21)|(3u<<23))) && ((cr>>11)&3)!=3 && ((cr>>13)&3)!=3 && ((cr>>6)&3)!=3;
}
bool lq_st_dma_write(LqStDma *d,uint32_t offset,uint32_t value){
    if(!d || offset%4 || offset>=0xd0)return false;
    if(!d->clocked || d->held_reset)return true;
    LqStDma next=*d;
    if(offset<8)return false;
    if(offset<16){if(value&~0x0f7d0f7du)return false;const unsigned first=offset==8?0:4;
        for(unsigned i=first;i<first+4;++i)next.stream[i].flags&=(uint8_t)~(value>>flag_shift(i));
    }else {LqStDmaStream *s=&next.stream[(offset-16)/24];const unsigned reg=(offset-16)%24;
        if(reg==0){
            if(s->cr&EN){
                // Keep write-protected configuration; IRQ enables are live.
                if((value^s->cr)&~(EN|IRQ_MASK))return false;
                s->cr=(s->cr&~IRQ_MASK)|(value&IRQ_MASK);
                if(!(value&EN)){s->stopping=true;if(direction(s)==1)s->count=0;else s->draining=s->count!=0;}
            }else {
                if(!supported(value))return false;
                s->cr=value;
                if(value&EN){
                    if(s->flags)return false;
                    if(direction(s)==2){
                        if(d->controller!=2 || (value&((1u<<8)|(1u<<18))))return false;
                        s->fcr|=4;s->cr&=~(1u<<5);
                    }else {
                        if(value&(1u<<5))return false;
                        if(direct(s))s->cr=(s->cr&~((3u<<13)|(1u<<15)))|(((s->cr>>11)&3)<<13);
                        if(s->cr&(1u<<18))s->cr|=1u<<8;
                    }
                    if(s->reload*psize(s)%msize(s))return false;
                    s->ndtr=s->reload;pointers(s);
                }
            }
        }else {
            if(s->cr&EN){
                if((s->cr&(1u<<18)) && (reg==12 || reg==16)){
                    const bool target1=(s->cr&(1u<<19))!=0;
                    if((reg==16)==target1)fail(s);else if(reg==16)s->m1ar=value;else s->m0ar=value;
                    *d=next;return true;
                }return false;
            }
            switch(reg){case 4:if(value>65535)return false;s->ndtr=s->reload=value;break;
            case 8:s->par=value;break;case 12:s->m0ar=value;break;case 16:s->m1ar=value;break;
            case 20:if(value&~0xbfu)return false;s->fcr=value&0x87;break;default:return false;}
        }
    }*d=next;return true;
}
bool lq_st_dma_irq(const LqStDma *d,unsigned stream){
    if(!d || stream>=8 || d->held_reset)return false;
    const LqStDmaStream *s=&d->stream[stream];
    return ((s->flags&TC) && (s->cr&16)) || ((s->flags&HT) && (s->cr&8)) || ((s->flags&TE) && (s->cr&4)) || ((s->flags&FE) && (s->fcr&128));
}
bool lq_st_dma_requests(LqStDma *d,const uint8_t levels[8]){if(!d || !levels)return false;memcpy(d->requests,levels,8);return true;}
