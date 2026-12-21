/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_timer.h"
#include <string.h>
#define CEN 1u
#define UDIS 2u
#define URS 4u
#define OPM 8u
#define DIR 16u
#define ARPE 128u
static unsigned channel_config(const LqStTimer *t,unsigned c){return (t->ccmr[c/2]>>((c%2)*8))&255;}
static unsigned mode(const LqStTimer *t,unsigned c){return (channel_config(t,c)>>4)&7;}
static void refresh_ref(LqStTimer *t){
    for(unsigned c=0;c<4;++c){const unsigned m=mode(t,c);
        if(m==4 || m==5)t->oc_ref[c]=m==5;
        else if(m>=6){const bool active=(t->cr1&DIR)?t->cnt<=t->active_ccr[c]:t->cnt<t->active_ccr[c];t->oc_ref[c]=m==6?active:!active;}
    }
}
static void compare(LqStTimer *t,unsigned c,uint64_t matches,bool drive){
    if(!matches)return;
    t->sr|=2u<<c;
    if(drive)switch(mode(t,c)){case 1:t->oc_ref[c]=true;break;case 2:t->oc_ref[c]=false;break;case 3:if(matches&1)t->oc_ref[c]=!t->oc_ref[c];break;default:break;}
}
static uint64_t match_ticks(const LqStTimer *t,unsigned c){
    uint64_t distance=((t->cr1&DIR)?(uint64_t)t->cnt-t->active_ccr[c]:(uint64_t)t->active_ccr[c]-t->cnt)&t->mask;
    return distance?distance:(uint64_t)t->mask+1;
}
static void registers_reset(LqStTimer *t){
    t->cr1=t->dier=t->sr=t->cnt=t->psc=t->active_psc=t->psc_count=0;
    t->arr=t->active_arr=t->mask;
    memset(t->ccmr,0,sizeof(t->ccmr));t->ccer=0;
    memset(t->ccr,0,sizeof(t->ccr));memset(t->active_ccr,0,sizeof(t->active_ccr));memset(t->oc_ref,0,sizeof(t->oc_ref));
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
    for(unsigned c=0;c<4;++c)t->active_ccr[c]=t->ccr[c];
    if(!software || !(t->cr1&URS))t->sr|=1;
    if(t->cr1&OPM)t->cr1&=~CEN;
}
static void partial(LqStTimer *t,uint64_t cycles){
    const uint64_t total=cycles+t->psc_count,ticks=total/((uint64_t)t->active_psc+1);
    for(unsigned c=0;c<4;++c)if(match_ticks(t,c)<=ticks)compare(t,c,1,true);
    t->psc_count=(uint32_t)(total%((uint64_t)t->active_psc+1));
    t->cnt=(uint32_t)((t->cr1&DIR)?(uint64_t)t->cnt-ticks:(uint64_t)t->cnt+ticks)&t->mask;
    refresh_ref(t);
}
static void count(LqStTimer *t,uint64_t cycles){
    if(!running(t) || !cycles)return;
    const uint64_t first=until_update(t);
    if(cycles<first){partial(t,cycles);return;}
    partial(t,first-1);cycles-=first;t->psc_count=0;update(t,false);
    t->cnt=(t->cr1&DIR)?t->active_arr:0;
    for(unsigned c=0;c<4;++c){const bool match=t->active_ccr[c]==t->cnt;if(match || t->active_ccr[c]>t->active_arr)compare(t,c,1,match);}
    refresh_ref(t);if(!running(t))return;
    const uint64_t period=((uint64_t)t->active_arr+1)*((uint64_t)t->active_psc+1);
    if(cycles>=period){const uint64_t wraps=cycles/period;cycles%=period;update(t,false);
        for(unsigned c=0;c<4;++c)compare(t,c,wraps,t->active_ccr[c]<=t->active_arr);}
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
        case 24:case 28:value=next.ccmr[(at-24)/4];break;case 32:value=next.ccer;break;
        case 52:case 56:case 60:case 64:value=next.ccr[(at-52)/4];break;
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
    case 12:if(value&~31u)return false;next.dier=value;break;
    case 16:next.sr&=value&31u;break;
    case 20:
        if(value&~31u)return false;
        if(value&1){update(&next,true);next.cnt=(next.cr1&DIR)?next.active_arr:0;next.psc_count=0;}
        for(unsigned c=0;c<4;++c)if(value&(2u<<c))compare(&next,c,1,false);
        break;
    case 24:case 28:
        if(value&~0x7c7cu)return false;
        next.ccmr[(at-24)/4]=value;
        for(unsigned c=0;c<4;++c)if(!(channel_config(&next,c)&8))next.active_ccr[c]=next.ccr[c];
        break;
    case 32:if(value&~0x3333u)return false;next.ccer=value;break;
    case 36:next.cnt=value&next.mask;break;
    case 40:next.psc=value&0xffffu;break;
    case 44:next.arr=value&next.mask;if(!(next.cr1&ARPE))next.active_arr=next.arr;break;
    case 52:case 56:case 60:case 64:{const unsigned c=(at-52)/4;next.ccr[c]=value&next.mask;if(!(channel_config(&next,c)&8))next.active_ccr[c]=next.ccr[c];break;}
    default:if(value)return false;break;
    }
    refresh_ref(&next);*t=next;return true;
}
bool lq_st_timer_irq(const LqStTimer *t){return t && !t->held_reset && (t->sr&t->dier&31)!=0;}
LqStTimerOutput lq_st_timer_output(const LqStTimer *t,unsigned c){
    LqStTimerOutput out={false,false};if(!t || c>=4 || t->held_reset)return out;
    out.enabled=(t->ccer&(1u<<(c*4)))!=0;out.high=t->oc_ref[c]^((t->ccer&(2u<<(c*4)))!=0);return out;
}
bool lq_st_timer_deadline(const LqStTimer *t,uint64_t *at){
    if(!t || !at)return false;
    if(!running(t)){*at=UINT64_MAX;return true;}
    const uint64_t update_cycles=until_update(t);uint64_t cycles=UINT64_MAX;
    if((t->dier&1) && !(t->sr&1) && !(t->cr1&UDIS))cycles=update_cycles;
    for(unsigned c=0;c<4;++c){
        const unsigned m=mode(t,c);const bool output=(t->ccer&(1u<<(c*4))) && m!=0;
        const bool interrupt=(t->dier&~t->sr&(2u<<c))!=0;
        if(!output && !interrupt)continue;
        if(update_cycles<cycles)cycles=update_cycles;
        const uint64_t match=match_ticks(t,c)*((uint64_t)t->active_psc+1)-t->psc_count;
        if(match<cycles)cycles=match;
    }
    if(cycles==UINT64_MAX){*at=UINT64_MAX;return true;}
    return lq_tick_clock_deadline(&t->clock,cycles,at);
}
