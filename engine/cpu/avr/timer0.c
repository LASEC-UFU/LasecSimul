/* Independent register/counter model, not derived from a vendor emulator.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "timer0.h"
#include <errno.h>
#include <string.h>

static unsigned mode(const LqAvrTimer0* t){return (t->control_a&3u)|((t->control_b&8u)>>1);}
static unsigned divisor(const LqAvrTimer0* t){
    static const unsigned values[]={0,1,8,64,256,1024};
    unsigned cs=t->control_b&7u;return cs<6?values[cs]:0;
}
static bool pwm(const LqAvrTimer0* t){return (mode(t)&3u)==3;}
static bool valid(const LqAvrTimer0* t){
    return t && (t->irq[0]==15 || t->irq[0]==22) && t->irq[1]+2==t->irq[0] && t->irq[2]+1==t->irq[0] &&
        !(t->control_a&0xfcu) && !(t->control_b&0xf0u) && (t->control_b&7u)<6 &&
        (mode(t)==0 || mode(t)==2 || mode(t)==3 || mode(t)==7) && t->phase<1024 &&
        !(t->flags&0xf8u) && !(t->mask&0xf8u) && !(t->gtccr&0x7eu) && (!(t->gtccr&1) || (t->gtccr&0x80));
}
int lq_avr_timer0_init(LqAvrTimer0* t,const char* model){
    if(!t || !model)return -EINVAL;
    LqAvrTimer0 next={0};
    if(!strcmp(model,"atmega328p"))next.irq[0]=15;
    else if(!strcmp(model,"atmega32u4"))next.irq[0]=22;
    else return -ENOTSUP;
    next.irq[1]=(uint8_t)(next.irq[0]-2);next.irq[2]=(uint8_t)(next.irq[0]-1);*t=next;return 0;
}
static void tick(LqAvrTimer0* t){
    const unsigned m=mode(t),old=t->counter;
    const bool a=!t->block_compare && old==t->active[0],b=!t->block_compare && old==t->active[1];
    if(a)t->flags|=2;
    if(b)t->flags|=4;
    t->block_compare=false;
    const bool clear=m==2?a:m==7?a:old==255;
    if((m==0 || m==2)?old==255:clear)t->flags|=1;
    t->counter=(uint8_t)(clear?0:old+1);
    /* For fast PWM the transfer belongs to the TOP -> BOTTOM edge. Compare
     * decisions on that edge still use the previous active values. */
    if(pwm(t) && clear){t->active[0]=t->ocr[0];t->active[1]=t->ocr[1];}
}
static void ticks(LqAvrTimer0* t,uint64_t remaining){
    while(remaining){
        unsigned top=(mode(t)==2 || mode(t)==7)?t->active[0]:255;
        unsigned period=top+1;
        bool stable=!t->block_compare && t->counter<=top &&
            (!pwm(t) || (t->active[0]==t->ocr[0] && t->active[1]==t->ocr[1]));
        if(stable && remaining>=period){
            /* One full orbit sets every reachable flag and returns the same
             * counter state. Subsequent complete orbits cannot change state. */
            for(unsigned i=0;i<period;++i)tick(t);
            remaining%=period;
        }else{tick(t);--remaining;}
    }
}
int lq_avr_timer0_advance(LqAvrTimer0* t,uint64_t cycle){
    if(!valid(t))return -EINVAL;
    if(cycle<t->cycle)return -ERANGE;
    const uint64_t delta=cycle-t->cycle;const unsigned div=divisor(t);
    if(!(t->gtccr&1)){
        if(div){const uint64_t count=delta/div+((t->phase%div)+(delta%div))/div;ticks(t,count);}
        t->phase=(uint16_t)((t->phase+delta%1024)%1024);
    }
    t->cycle=cycle;return 0;
}
static bool mapped(uint16_t address){return address==0x35 || (address>=0x43 && address<=0x48) || address==0x6e;}
int lq_avr_timer0_read(void* opaque,uint16_t address,uint64_t cycle,uint8_t* out){
    LqAvrTimer0* t=opaque;if(!valid(t) || !out)return -EINVAL;
    if(!mapped(address))return -ENOTSUP;
    int s=lq_avr_timer0_advance(t,cycle);if(s)return s;
    switch(address){
    case 0x35:*out=t->flags;break;case 0x43:*out=t->gtccr;break;
    case 0x44:*out=t->control_a;break;case 0x45:*out=t->control_b;break;
    case 0x46:*out=t->counter;break;case 0x47:*out=t->ocr[0];break;
    case 0x48:*out=t->ocr[1];break;default:*out=t->mask;break;
    }return 0;
}
int lq_avr_timer0_write(void* opaque,uint16_t address,uint8_t value,uint64_t cycle){
    LqAvrTimer0* t=opaque;if(!valid(t))return -EINVAL;
    if(!mapped(address))return -ENOTSUP;
    /* Validate the complete request before advancing time or changing state. */
    if(address==0x43 && (value&2))return -ENOTSUP;
    if(address==0x44 || address==0x45){
        LqAvrTimer0 candidate=*t;
        if(address==0x44){if(value&0xf0)return -ENOTSUP;candidate.control_a=value&3;}
        else {candidate.control_b=value&15;if((value&0xc0) && pwm(&candidate))return -ENOTSUP;}
        if(!valid(&candidate))return -ENOTSUP;
    }
    int s=lq_avr_timer0_advance(t,cycle);if(s)return s;
    switch(address){
    case 0x35:t->flags&=(uint8_t)~(value&7);break;
    case 0x43:
        if(value&1)t->phase=0;
        t->gtccr=(uint8_t)((value&0x80)?value&0x81:0);break;
    case 0x44:t->control_a=value&3;break;
    case 0x45:t->control_b=value&15;break;
    case 0x46:t->counter=value;t->block_compare=true;break;
    case 0x47:case 0x48:{unsigned i=address-0x47;t->ocr[i]=value;if(!pwm(t))t->active[i]=value;break;}
    default:t->mask=value&7;break;
    }
    if(!pwm(t)){t->active[0]=t->ocr[0];t->active[1]=t->ocr[1];}
    return 0;
}
int lq_avr_timer0_irqs(const LqAvrTimer0* t,uint64_t* lines){
    if(!valid(t) || !lines)return -EINVAL;
    uint64_t bits=0;for(unsigned i=0;i<3;++i)if(t->flags&t->mask&(1u<<i))bits|=UINT64_C(1)<<t->irq[i];
    *lines=bits;return 0;
}
int lq_avr_timer0_accept_irq(LqAvrTimer0* t,unsigned line,uint64_t cycle){
    if(!valid(t))return -EINVAL;
    unsigned i=0;while(i<3 && t->irq[i]!=line)++i;if(i==3)return -ENOTSUP;
    int s=lq_avr_timer0_advance(t,cycle);if(s)return s;
    t->flags&=(uint8_t)~(1u<<i);return 0;
}
int lq_avr_timer0_deadline(const LqAvrTimer0* t,uint64_t* cycle){
    if(!valid(t) || !cycle)return -EINVAL;
    const unsigned div=divisor(t);*cycle=UINT64_MAX;
    if(!div || (t->gtccr&1) || t->flags==7)return 0;
    LqAvrTimer0 probe=*t;
    /* At most one transient orbit (buffer/suppression/missed TOP) and one
     * stable orbit. Unreachable B compares in CTC need no periodic polling. */
    for(unsigned n=1;n<=513;++n){
        tick(&probe);if(probe.flags!=t->flags){
            uint64_t distance=(uint64_t)n*div-t->phase%div;
            if(distance<=UINT64_MAX-t->cycle)*cycle=t->cycle+distance;
            break;
        }
    }return 0;
}
