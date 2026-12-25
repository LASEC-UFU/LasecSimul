/* Independent 8-bit counter timeline and Timer2-only clock/register rules.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "timer2.h"
#include <errno.h>
#include <string.h>
static unsigned mode(const LqAvrTimer2* t){return (t->control_a&3)|((t->control_b&8)>>1);}
static unsigned divisor(const LqAvrTimer2* t){const unsigned d[]={0,1,8,32,64,128,256,1024};return d[t->control_b&7];}
static bool pwm(const LqAvrTimer2* t){return mode(t)==1 || mode(t)==3 || mode(t)==7;}
static bool pending(const LqAvrTimer2* t){return t->active[0]!=t->ocr[0] || t->active[1]!=t->ocr[1];}
static bool valid(const LqAvrTimer2* t){
    return t && !(t->control_a&0xfc) && !(t->control_b&0xf0) &&
        (mode(t)==0 || mode(t)==1 || mode(t)==2 || mode(t)==3 || mode(t)==7) &&
        t->phase<1024 && !(t->flags&0xf8) && !(t->mask&0xf8) && !(t->gtccr&0x7d) &&
        (!(t->gtccr&2) || (t->gtccr&0x80)) &&
        (mode(t)!=1 || (!(t->down && !t->counter) && !(!t->down && t->counter==255)));
}
int lq_avr_timer2_init(LqAvrTimer2* t,const char* name){
    if(!t || !name)return -EINVAL;
    if(strcmp(name,"atmega328p"))return -ENOTSUP;
    LqAvrTimer2 n={0};*t=n;return 0;
}
static void tick(LqAvrTimer2* t){
    const unsigned m=mode(t),old=t->counter;const uint8_t* values=t->hold?t->prior:t->active;
    const bool a=!t->block_compare && old==values[0],b=!t->block_compare && old==values[1];
    if(a)t->flags|=2;
    if(b)t->flags|=4;
    t->block_compare=false;t->hold=false;
    if(m==1){
        if(t->down){t->counter=(uint8_t)(old-1);if(!t->counter){t->down=false;t->flags|=1;}}
        else {t->counter=(uint8_t)(old+1);if(t->counter==255){t->down=true;
            if(pending(t)){memcpy(t->prior,t->active,2);memcpy(t->active,t->ocr,2);t->hold=true;}}}
    }else {
        const bool clear=m==2?a:m==7?old==t->active[0]:old==255;
        if((m==0 || m==2)?old==255:clear)t->flags|=1;
        t->counter=(uint8_t)(clear?0:old+1);
        if(pwm(t) && clear)memcpy(t->active,t->ocr,2);
    }
}
static void ticks(LqAvrTimer2* t,uint64_t n){
    while(n){
        unsigned top=(mode(t)==2 || mode(t)==7)?t->active[0]:255;
        unsigned period=mode(t)==1?510:top+1;
        bool stable=!t->block_compare && !t->hold && t->counter<=top && (!pwm(t) || !pending(t));
        if(stable && n>=period){for(unsigned i=0;i<period;++i)tick(t);n%=period;}
        else {tick(t);--n;}
    }
}
int lq_avr_timer2_advance(LqAvrTimer2* t,uint64_t cycle){
    if(!valid(t))return -EINVAL;
    if(cycle<t->cycle)return -ERANGE;
    const uint64_t delta=cycle-t->cycle;const unsigned div=divisor(t);
    if(!(t->gtccr&2)){
        if(div)ticks(t,delta/div+((t->phase%div)+(delta%div))/div);
        t->phase=(uint16_t)((t->phase+delta%1024)%1024);
    }t->cycle=cycle;return 0;
}
static bool mapped(uint16_t a){return a==0x37 || a==0x43 || a==0x70 || (a>=0xb0 && a<=0xb4) || a==0xb6;}
int lq_avr_timer2_read(void* opaque,uint16_t a,uint64_t cycle,uint8_t* out){
    LqAvrTimer2* t=opaque;if(!valid(t) || !out)return -EINVAL;
    if(!mapped(a))return -ENOTSUP;
    LqAvrTimer2 n=*t;int s=lq_avr_timer2_advance(&n,cycle);if(s)return s;uint8_t v=0;
    switch(a){case 0x37:v=n.flags;break;case 0x43:v=n.gtccr;break;case 0x70:v=n.mask;break;
    case 0xb0:v=n.control_a;break;case 0xb1:v=n.control_b;break;case 0xb2:v=n.counter;break;
    case 0xb3:case 0xb4:v=n.ocr[a-0xb3];break;default:break;}
    *t=n;*out=v;return 0;
}
int lq_avr_timer2_write(void* opaque,uint16_t a,uint8_t v,uint64_t cycle){
    LqAvrTimer2* t=opaque;if(!valid(t))return -EINVAL;
    if(!mapped(a))return -ENOTSUP;
    LqAvrTimer2 n=*t;int s=lq_avr_timer2_advance(&n,cycle);if(s)return s;const unsigned before=mode(&n);
    switch(a){
    case 0x37:n.flags&=(uint8_t)~(v&7);break;
    case 0x70:n.mask=v&7;break;
    case 0x43:if(v&0x7d)return -ENOTSUP;if(v&2)n.phase=0;n.gtccr=(uint8_t)(v&0x80?v&0x82:0);break;
    case 0xb0:if(v&0xfc)return -ENOTSUP;n.control_a=v;break;
    case 0xb1:if(v&0x30)return -ENOTSUP;n.control_b=v&15;if((v&0xc0) && pwm(&n))return -ENOTSUP;break;
    case 0xb2:n.counter=v;n.block_compare=true;n.hold=false;
        if(mode(&n)==1)n.down=v==255?true:!v?false:n.down;
        break;
    case 0xb3:case 0xb4:n.ocr[a-0xb3]=v;break;
    default:if(v&0x60)return -ENOTSUP;break;
    }
    if(mode(&n)!=before){n.hold=false;n.down=mode(&n)==1 && n.counter==255;}
    if(!pwm(&n))memcpy(n.active,n.ocr,2);
    if(!valid(&n))return -ENOTSUP;
    *t=n;return 0;
}
int lq_avr_timer2_irqs(const LqAvrTimer2* t,uint64_t* out){
    if(!valid(t) || !out)return -EINVAL;
    const unsigned lines[]={8,6,7};uint64_t bits=0;
    for(unsigned i=0;i<3;++i)if(t->flags&t->mask&(1u<<i))bits|=UINT64_C(1)<<lines[i];
    *out=bits;return 0;
}
int lq_avr_timer2_accept_irq(LqAvrTimer2* t,unsigned line,uint64_t cycle){
    if(!valid(t))return -EINVAL;
    unsigned i=line==8?0:line==6?1:line==7?2:3;if(i==3)return -ENOTSUP;
    LqAvrTimer2 n=*t;int s=lq_avr_timer2_advance(&n,cycle);if(s)return s;
    n.flags&=(uint8_t)~(1u<<i);*t=n;return 0;
}
int lq_avr_timer2_deadline(const LqAvrTimer2* t,uint64_t* out){
    if(!valid(t) || !out)return -EINVAL;
    uint64_t due=UINT64_MAX;const unsigned div=divisor(t);
    if(div && !(t->gtccr&2) && t->flags!=7){
        LqAvrTimer2 n=*t;
        /* Pending transfer/hold/suppression plus a complete stable orbit.
         * No synchronous Timer2 orbit in this profile exceeds 510 clocks. */
        for(unsigned i=1;i<=1533;++i){tick(&n);if(n.flags!=t->flags){
            uint64_t distance=(uint64_t)i*div-t->phase%div;
            if(distance<=UINT64_MAX-t->cycle)due=t->cycle+distance;
            break;
        }}
    }*out=due;return 0;
}
