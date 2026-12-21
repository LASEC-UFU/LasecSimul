/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_timer.h"
#include <string.h>
#define CEN 1u
#define UDIS 2u
#define URS 4u
#define OPM 8u
#define DIR 16u
#define ARPE 128u
static void registers_reset(LqStTimer *t){
    t->cr1=t->dier=t->sr=t->cnt=t->psc=t->active_psc=t->psc_count=0;
    t->arr=t->active_arr=t->mask;
}
bool lq_st_timer_init(LqStTimer *t,unsigned bits,uint64_t origin,uint64_t num,uint64_t den){
    if(!t || (bits!=16 && bits!=32))return false;
    LqStTimer next;memset(&next,0,sizeof(next));next.mask=bits==16?0xffffu:0xffffffffu;
    if(!lq_tick_clock_init(&next.clock,origin,num,den))return false;
    registers_reset(&next);*t=next;return true;
}
static bool running(const LqStTimer *t){return t->clocked && !t->held_reset && (t->cr1&CEN) && t->active_arr;}
static uint64_t until_update(const LqStTimer *t){
    uint64_t ticks;
    if(t->cr1&DIR)ticks=(uint64_t)t->cnt+1;
    else if(t->cnt<=t->active_arr)ticks=(uint64_t)t->active_arr-t->cnt+1;
    else ticks=(uint64_t)t->mask-t->cnt+1+(uint64_t)t->active_arr+1;
    return ticks*((uint64_t)t->active_psc+1)-t->psc_count;
}
static void update(LqStTimer *t,bool software){
    if(t->cr1&UDIS)return;
    t->active_psc=t->psc;t->active_arr=t->arr;
    if(!software || !(t->cr1&URS))t->sr|=1;
    if(t->cr1&OPM)t->cr1&=~CEN;
}
static void partial(LqStTimer *t,uint64_t cycles){
    const uint64_t total=cycles+t->psc_count,ticks=total/((uint64_t)t->active_psc+1);
    t->psc_count=(uint32_t)(total%((uint64_t)t->active_psc+1));
    t->cnt=(uint32_t)((t->cr1&DIR)?(uint64_t)t->cnt-ticks:(uint64_t)t->cnt+ticks)&t->mask;
}
static void count(LqStTimer *t,uint64_t cycles){
    if(!running(t) || !cycles)return;
    const uint64_t first=until_update(t);
    if(cycles<first){partial(t,cycles);return;}
    cycles-=first;t->psc_count=0;update(t,false);
    t->cnt=(t->cr1&DIR)?t->active_arr:0;
    if(!running(t))return;
    const uint64_t period=((uint64_t)t->active_arr+1)*((uint64_t)t->active_psc+1);
    if(cycles>=period){cycles%=period;update(t,false);}
    partial(t,cycles);
}
bool lq_st_timer_advance(LqStTimer *t,uint64_t now){
    if(!t)return false;
    LqStTimer next=*t;uint64_t cycles;
    if(!lq_tick_clock_advance(&next.clock,now,&cycles))return false;
    count(&next,cycles);*t=next;return true;
}
bool lq_st_timer_clock(LqStTimer *t,uint64_t now,uint64_t num,uint64_t den,bool gate,bool reset){
    if(!t)return false;
    LqStTimer next=*t;uint64_t cycles;
    if(!lq_tick_clock_rate(&next.clock,now,num,den,&cycles))return false;
    count(&next,cycles);
    if(reset && !next.held_reset)registers_reset(&next);
    next.clocked=gate;next.held_reset=reset;*t=next;return true;
}
static bool known(uint32_t at){
    switch(at){case 0:case 4:case 8:case 12:case 16:case 20:case 24:case 28:case 32:
    case 36:case 40:case 44:case 52:case 56:case 60:case 64:case 72:case 76:case 80:return true;default:return false;}
}
bool lq_st_timer_read(LqStTimer *t,uint32_t at,uint64_t now,uint32_t *out){
    if(!t || !out || !known(at))return false;
    LqStTimer next=*t;if(!lq_st_timer_advance(&next,now))return false;
    uint32_t value=0;
    if(next.clocked && !next.held_reset)switch(at){
        case 0:value=next.cr1;break;case 12:value=next.dier;break;case 16:value=next.sr;break;
        case 36:value=next.cnt;break;case 40:value=next.psc;break;case 44:value=next.arr;break;default:break;
    }
    *t=next;*out=value;return true;
}
bool lq_st_timer_write(LqStTimer *t,uint32_t at,uint32_t value,uint64_t now){
    if(!t || !known(at))return false;
    LqStTimer next=*t;if(!lq_st_timer_advance(&next,now))return false;
    if(next.clocked && !next.held_reset)switch(at){
    case 0:
        if((value&~0x39fu) || (value&0x300u)==0x300u)return false;
        if(!(value&ARPE) && (next.cr1&ARPE))next.active_arr=next.arr;
        next.cr1=value;break;
    case 12:if(value&~1u)return false;next.dier=value;break;
    case 16:next.sr&=value&1u;break;
    case 20:
        if(value&~1u)return false;
        if(value&1){update(&next,true);next.cnt=(next.cr1&DIR)?next.active_arr:0;next.psc_count=0;}break;
    case 36:next.cnt=value&next.mask;break;
    case 40:next.psc=value&0xffffu;break;
    case 44:next.arr=value&next.mask;if(!(next.cr1&ARPE))next.active_arr=next.arr;break;
    default:if(value)return false;break;
    }
    *t=next;return true;
}
bool lq_st_timer_irq(const LqStTimer *t){return t && !t->held_reset && (t->sr&t->dier&1)!=0;}
bool lq_st_timer_deadline(const LqStTimer *t,uint64_t *at){
    if(!t || !at)return false;
    if(!running(t) || !(t->dier&1) || (t->sr&1) || (t->cr1&UDIS)){*at=UINT64_MAX;return true;}
    return lq_tick_clock_deadline(&t->clock,until_update(t),at);
}
