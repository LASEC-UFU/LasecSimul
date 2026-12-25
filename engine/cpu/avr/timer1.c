/* Independent counter math, byte transactions and finite IRQ topology.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "timer1.h"
#include <errno.h>
#include <limits.h>
#include <string.h>
static unsigned mode(const LqAvrTimer1* t){return (t->control_a&3)|((t->control_b&0x18)>>1);}
static bool phase_mode(unsigned m){return m>=1 && m<=3;}
static bool pwm(unsigned m){return m!=0 && m!=4;}
static unsigned top(const LqAvrTimer1* t){unsigned m=mode(t);return m==0?65535:m==4?t->active[0]:(1u<<(8+(m-1)%4))-1;}
static unsigned div_value(const LqAvrTimer1* t){const unsigned d[]={0,1,8,64,256,1024};return d[t->control_b&7];}
static unsigned bits(const LqAvrTimer1* t){return t->channels==3?0x2f:0x27;}
static unsigned auto_bits(const LqAvrTimer1* t){return t->channels==3?15:7;}
static bool valid(const LqAvrTimer1* t){
    return t && (t->unit==1 || (t->unit==3 && t->channels==3)) &&
        (t->channels==2 || t->channels==3) && t->irq[0]==(t->unit==3?34:t->channels==2?12:19) &&
        t->irq[1]==(t->unit==3?31:t->channels==2?10:16) && t->irq[2]==(t->unit==3?32:t->channels==2?11:17) &&
        t->irq[3]==(t->unit==3?33:t->channels==2?255:18) && t->irq[4]==(t->unit==3?30:t->channels==2?9:15) &&
        !(t->control_a&0xfc) && !(t->control_b&0xb0) && (t->control_b&7)<6 && mode(t)<8 &&
        t->phase<1024 && !(t->flags&~bits(t)) && !(t->mask&~bits(t)) && !(t->gtccr&0x7e) &&
        (!(t->gtccr&1) || (t->gtccr&0x80)) && (!pwm(mode(t)) || t->counter<=top(t)) &&
        (!phase_mode(mode(t)) || (!(t->down && !t->counter) && !(!t->down && t->counter==top(t))));
}
int lq_avr_timer1_init(LqAvrTimer1* t,const char* name){
    if(!t || !name)return -EINVAL;
    LqAvrTimer1 n={0};n.unit=1;
    if(!strcmp(name,"atmega328p")){const uint8_t irqs[]={12,10,11,255,9};n.channels=2;memcpy(n.irq,irqs,sizeof(irqs));}
    else if(!strcmp(name,"atmega32u4")){const uint8_t irqs[]={19,16,17,18,15};n.channels=3;memcpy(n.irq,irqs,sizeof(irqs));}
    else return -ENOTSUP;
    *t=n;return 0;
}
int lq_avr_timer3_init(LqAvrTimer1* t,const char* name){
    if(!t || !name)return -EINVAL;
    if(strcmp(name,"atmega32u4"))return -ENOTSUP;
    LqAvrTimer1 n={0};const uint8_t irqs[]={34,31,32,33,30};
    n.unit=3;n.channels=3;memcpy(n.irq,irqs,sizeof(irqs));*t=n;return 0;
}
static bool pending(const LqAvrTimer1* t){for(unsigned i=0;i<t->channels;++i)if(t->active[i]!=t->ocr[i])return true;return false;}
static unsigned position(const LqAvrTimer1* t){return t->down?2*top(t)-t->counter:t->counter;}
static uint64_t transfer_in(const LqAvrTimer1* t){
    if(!pwm(mode(t)) || !pending(t))return UINT64_MAX;
    if(phase_mode(mode(t))){const unsigned p=2*top(t),pos=position(t),d=(top(t)+p-pos)%p;return d?d:p;}
    return top(t)-t->counter+1;
}
static void compare_range(LqAvrTimer1* t,uint64_t n,unsigned start,unsigned period,bool cyclic){
    for(unsigned i=0;i<t->channels;++i){
        const unsigned o=t->active[i];
        if(o>=period)continue;
        uint64_t d=cyclic?(o+period-start)%period+1:o>=start?o-start+1:UINT64_MAX;
        if(n>=d)t->flags|=(uint8_t)(2u<<i);
    }
}
static void stable(LqAvrTimer1* t,uint64_t n){
    const unsigned m=mode(t),limit=top(t),old=t->counter;
    if(phase_mode(m)){
        const unsigned p=2*limit,pos=position(t);
        for(unsigned i=0;i<t->channels;++i)if(t->active[i]<=limit){
            unsigned a=t->active[i],b=(p-a)%p;
            uint64_t da=(a+p-pos)%p+1,db=(b+p-pos)%p+1;
            if(n>=da || n>=db)t->flags|=(uint8_t)(2u<<i);
        }
        if(n>=p-pos)t->flags|=1;
        const unsigned end=(unsigned)((pos+n%p)%p);
        t->counter=(uint16_t)(end<=limit?end:p-end);t->down=end>=limit;
    }else if(m==4){
        uint64_t first=old<=limit?limit-old+1:65536u-old;
        uint64_t segment=n<first?n:first;
        compare_range(t,segment,old,65536,false);
        if(n<first){t->counter=(uint16_t)(old+n);return;}
        if(old>limit || limit==65535)t->flags|=1;
        n-=first;t->counter=0;const unsigned p=limit+1;
        if(n>=p){compare_range(t,p,0,p,false);if(limit==65535)t->flags|=1;n%=p;}
        compare_range(t,n,0,p,false);t->counter=(uint16_t)n;
    }else {
        const unsigned p=limit+1;
        compare_range(t,n,old,p,true);
        if(n>=p-old)t->flags|=1;
        t->counter=(uint16_t)((old+n%p)%p);
    }
}
static void tick_special(LqAvrTimer1* t){
    const unsigned m=mode(t),old=t->counter,limit=top(t);const bool blocked=t->block_compare;
    const uint16_t* values=t->hold?t->prior:t->active;
    if(!blocked)for(unsigned i=0;i<t->channels;++i)if(old==values[i])t->flags|=(uint8_t)(2u<<i);
    t->block_compare=false;t->hold=false;
    if(m==4){if(!blocked && old==t->active[0])t->counter=0;else {t->counter=(uint16_t)(old+1);if(old==65535)t->flags|=1;}return;}
    if(phase_mode(m)){
        if(t->down){t->counter=(uint16_t)(old-1);if(!t->counter){t->down=false;t->flags|=1;}}
        else {t->counter=(uint16_t)(old+1);if(t->counter==limit){t->down=true;if(pending(t)){memcpy(t->prior,t->active,sizeof(t->prior));memcpy(t->active,t->ocr,sizeof(t->active));t->hold=true;}}}
    }else {
        t->counter=(uint16_t)(old==limit?0:old+1);
        if(old==limit){t->flags|=1;if(pwm(m))memcpy(t->active,t->ocr,sizeof(t->active));}
    }
}
static void ticks(LqAvrTimer1* t,uint64_t n){
    while(n){
        if(t->block_compare || t->hold){tick_special(t);--n;continue;}
        uint64_t change=transfer_in(t);if(change>n){stable(t,n);return;}
        stable(t,change);n-=change;
        if(phase_mode(mode(t))){memcpy(t->prior,t->active,sizeof(t->prior));t->hold=true;}
        memcpy(t->active,t->ocr,sizeof(t->active));
    }
}
int lq_avr_timer1_advance(LqAvrTimer1* t,uint64_t cycle){
    if(!valid(t))return -EINVAL;
    if(cycle<t->cycle)return -ERANGE;
    const uint64_t delta=cycle-t->cycle;const unsigned d=div_value(t);
    if(!(t->gtccr&1)){
        if(d)ticks(t,delta/d+((t->phase%d)+(delta%d))/d);
        t->phase=(uint16_t)((t->phase+delta%1024)%1024);
    }t->cycle=cycle;return 0;
}
static bool mapped(const LqAvrTimer1* t,uint16_t a){return a==0x36 || a==0x43 || a==0x6f || (a>=0x80 && a<=0x82) || (a>=0x84 && a<=(t->channels==3?0x8d:0x8b));}
/* Translate only the actual Timer3 bytes. Return an unmapped sentinel for
 * Timer1's native addresses, including holes in either register block. */
static uint16_t canonical(const LqAvrTimer1* t,uint16_t a){
    if(t->unit!=3)return a;
    if(a==0x38)return 0x36;
    if(a==0x71)return 0x6f;
    if(a==0x43)return a;
    if(a>=0x90 && a<=0x9d)return (uint16_t)(a-0x10);
    return UINT16_MAX;
}
static uint16_t* word(LqAvrTimer1* t,uint16_t a){return a<0x86?&t->counter:a<0x88?&t->capture:&t->ocr[(a-0x88)/2];}
int lq_avr_timer1_read(void* opaque,uint16_t a,uint64_t cycle,uint8_t* out){
    LqAvrTimer1* t=opaque;if(!valid(t) || !out)return -EINVAL;a=canonical(t,a);if(!mapped(t,a))return -ENOTSUP;
    LqAvrTimer1 n=*t;int status=lq_avr_timer1_advance(&n,cycle);if(status)return status;uint8_t value=0;
    if(a==0x36)value=n.flags;else if(a==0x43)value=n.gtccr;else if(a==0x6f)value=n.mask;
    else if(a==0x80)value=n.control_a;else if(a==0x81)value=n.control_b;
    else if(a>=0x84){uint16_t v=*word(&n,a);if(a<0x88){if(!(a&1))n.temp=(uint8_t)(v>>8);value=(a&1)?n.temp:(uint8_t)v;}else value=(uint8_t)(a&1?v>>8:v);}
    *t=n;*out=value;return 0;
}
int lq_avr_timer1_write(void* opaque,uint16_t a,uint8_t value,uint64_t cycle){
    LqAvrTimer1* t=opaque;if(!valid(t))return -EINVAL;a=canonical(t,a);if(!mapped(t,a))return -ENOTSUP;
    LqAvrTimer1 n=*t;int status=lq_avr_timer1_advance(&n,cycle);if(status)return status;unsigned before=mode(&n);
    if(a==0x36)n.flags&=(uint8_t)~(value&bits(&n));
    else if(a==0x6f)n.mask=(uint8_t)(value&bits(&n));
    else if(a==0x43){if(value&0x7e)return -ENOTSUP;if(value&1)n.phase=0;n.gtccr=(uint8_t)(value&0x80?value&0x81:0);}
    else if(a==0x80){if(value&0xfc)return -ENOTSUP;n.control_a=value;}
    else if(a==0x81){if(value&0xb0 || (value&7)>=6)return -ENOTSUP;n.control_b=value;}
    else if(a==0x82){unsigned allowed=n.channels==3?0xe0:0xc0;if(value&~allowed || (value && pwm(mode(&n))))return -ENOTSUP;}
    else if(a&1)n.temp=value;
    else {*word(&n,a)=(uint16_t)(((unsigned)n.temp<<8)|value);if(a==0x84){n.block_compare=true;n.hold=false;if(phase_mode(mode(&n)))n.down=n.counter==top(&n)?true:!n.counter?false:n.down;}}
    if(!pwm(mode(&n)))memcpy(n.active,n.ocr,sizeof(n.active));
    if(mode(&n)!=before){n.hold=false;n.down=phase_mode(mode(&n)) && n.counter==top(&n);}
    if(!valid(&n))return -ENOTSUP;
    *t=n;return 0;
}
int lq_avr_timer1_irqs(const LqAvrTimer1* t,uint64_t* lines){
    if(!valid(t) || !lines)return -EINVAL;
    const unsigned masks[]={1,2,4,8,32};uint64_t result=0;
    for(unsigned i=0;i<5;++i)if(t->irq[i]<64 && (t->flags&t->mask&masks[i]))result|=UINT64_C(1)<<t->irq[i];
    *lines=result;return 0;
}
int lq_avr_timer1_accept_irq(LqAvrTimer1* t,unsigned line,uint64_t cycle){
    if(!valid(t))return -EINVAL;
    unsigned i=0;while(i<5 && t->irq[i]!=line)++i;if(i==5 || line>=64)return -ENOTSUP;
    LqAvrTimer1 n=*t;int status=lq_avr_timer1_advance(&n,cycle);if(status)return status;const unsigned masks[]={1,2,4,8,32};
    n.flags&=(uint8_t)~masks[i];*t=n;return 0;
}
int lq_avr_timer1_capture(LqAvrTimer1* t,bool rising,uint64_t cycle){
    if(!valid(t))return -EINVAL;
    LqAvrTimer1 n=*t;int status=lq_avr_timer1_advance(&n,cycle);if(status)return status;
    if(rising==((n.control_b&64)!=0)){n.capture=n.counter;n.flags|=32;}*t=n;return 0;
}
static uint64_t flag_in(const LqAvrTimer1* t){
    const unsigned m=mode(t),limit=top(t),count=t->counter;uint64_t best=UINT64_MAX;
    if(phase_mode(m)){
        const unsigned p=2*limit,pos=position(t);if(!(t->flags&1))best=p-pos;
        for(unsigned i=0;i<t->channels;++i)if(!(t->flags&(2u<<i)) && t->active[i]<=limit){
            unsigned a=t->active[i],b=(p-a)%p;uint64_t x=(a+p-pos)%p+1,y=(b+p-pos)%p+1;
            if(x<best)best=x;
            if(y<best)best=y;
        }
    }else {
        const unsigned p=limit+1,span=m==4 && count>limit?65536-count:p-count;
        if(!(t->flags&1) && (m!=4 || limit==65535 || count>limit))best=span;
        for(unsigned i=0;i<t->channels;++i)if(!(t->flags&(2u<<i))){
            const unsigned o=t->active[i];uint64_t d=UINT64_MAX;
            if(o>=count && o-count+1<=span)d=o-count+1;
            else if(o<=limit)d=(uint64_t)span+o+1;
            if(d<best)best=d;
        }
    }return best;
}
int lq_avr_timer1_deadline(const LqAvrTimer1* t,uint64_t* out){
    if(!valid(t) || !out)return -EINVAL;
    uint64_t answer=UINT64_MAX;const unsigned div=div_value(t);
    if(div && !(t->gtccr&1) && (t->flags&auto_bits(t))!=auto_bits(t)){
        LqAvrTimer1 n=*t;uint64_t elapsed=0;
        for(unsigned pass=0;pass<8;++pass){
            if(n.block_compare || n.hold){tick_special(&n);++elapsed;if(n.flags!=t->flags)break;continue;}
            uint64_t flag=flag_in(&n),change=transfer_in(&n);
            if(change<flag){ticks(&n,change);elapsed+=change;if(n.flags!=t->flags)break;continue;}
            if(flag==UINT64_MAX){elapsed=0;break;}elapsed+=flag;break;
        }
        if(elapsed){uint64_t distance=elapsed*div-t->phase%div;if(distance<=UINT64_MAX-t->cycle)answer=t->cycle+distance;}
    }*out=answer;return 0;
}
