/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/tick_clock.h"
#define LIMIT UINT64_C(1000000000000000)
#define NS UINT64_C(1000000000)
static uint64_t gcd(uint64_t a,uint64_t b){while(b){uint64_t r=a%b;a=b;b=r;}return a;}
static bool muldiv(uint64_t a,uint64_t b,uint64_t d,uint64_t *q,uint64_t *r){
    if(!b || a<=UINT64_MAX/b){uint64_t p=a*b;*q=p/d;*r=p%d;return true;}
    uint64_t quotient=0,remainder=0;
    for(unsigned bit=64;bit-- >0;){
        const uint64_t step=remainder*2+((a>>bit)&1)*b,extra=step/d;
        if(quotient>(UINT64_MAX-extra)/2)return false;
        quotient=quotient*2+extra;remainder=step%d;
    }
    *q=quotient;*r=remainder;return true;
}
static bool frequency(uint64_t *num,uint64_t *den){
    if(!*num || !*den)return false;
    uint64_t g=gcd(*num,*den);*num/=g;*den/=g;
    return *num<=LIMIT && *den<=LIMIT/NS;
}
static bool common(uint64_t a,uint64_t b,uint64_t *out){
    const uint64_t part=a/gcd(a,b);
    if(part>LIMIT/b)return false;
    *out=part*b;return true;
}
static bool valid(const LqTickClock *c){
    return c && c->now_ns!=UINT64_MAX && c->rate_num && c->rate_num<=LIMIT &&
        c->rate_den && c->rate_den<=LIMIT/NS && c->phase_den && c->phase_den<=LIMIT && c->phase_num<c->phase_den;
}
bool lq_tick_clock_init(LqTickClock *out,uint64_t now,uint64_t num,uint64_t den){
    if(!out || now==UINT64_MAX || !frequency(&num,&den))return false;
    const LqTickClock c={now,num,den,0,1};*out=c;return true;
}
bool lq_tick_clock_advance(LqTickClock *c,uint64_t now,uint64_t *cycles){
    if(!valid(c) || !cycles || now<c->now_ns || now==UINT64_MAX)return false;
    uint64_t whole,part,den;
    const uint64_t divisor=NS*c->rate_den;
    if(!muldiv(now-c->now_ns,c->rate_num,divisor,&whole,&part) || !common(c->phase_den,divisor,&den))return false;
    uint64_t phase=c->phase_num*(den/c->phase_den)+part*(den/divisor);
    if(phase>=den){if(whole==UINT64_MAX)return false;++whole;phase-=den;}
    const uint64_t g=gcd(phase,den);
    LqTickClock next=*c;next.now_ns=now;next.phase_num=phase/g;next.phase_den=den/g;
    *c=next;*cycles=whole;return true;
}
bool lq_tick_clock_rate(LqTickClock *c,uint64_t now,uint64_t num,uint64_t den,uint64_t *cycles){
    if(!valid(c) || !cycles || !frequency(&num,&den))return false;
    LqTickClock next=*c;uint64_t elapsed,domain;
    if(!lq_tick_clock_advance(&next,now,&elapsed) || !common(next.phase_den,NS*den,&domain))return false;
    next.rate_num=num;next.rate_den=den;*c=next;*cycles=elapsed;return true;
}
bool lq_tick_clock_deadline(const LqTickClock *c,uint64_t cycles,uint64_t *out){
    if(!valid(c) || !cycles || !out)return false;
    uint64_t whole=cycles,part=0;
    if(c->phase_num){--whole;part=c->phase_den-c->phase_num;}
    uint64_t ns,rem,units,fraction;
    const uint64_t divisor=NS*c->rate_den;
    if(!muldiv(whole,divisor,c->rate_num,&ns,&rem) ||
       !muldiv(part,divisor,c->phase_den,&units,&fraction))return false;
    const uint64_t sum=rem+units,extra=sum/c->rate_num+(sum%c->rate_num!=0 || fraction!=0);
    if(ns>UINT64_MAX-extra)return false;
    ns+=extra;
    if(ns>=UINT64_MAX-c->now_ns)return false;
    *out=c->now_ns+ns;return true;
}
