/* Timer4's own counter, shared high byte and synchronous register pipeline.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "timer4.h"
#include <errno.h>
#include <string.h>
static unsigned divisor(const LqAvrTimer4Domain* d){unsigned cs=d->control[1]&15;return cs?1u<<(cs-1):0;}
static bool pwm(const LqAvrTimer4Domain* d){return (d->control[0]&3) || (d->control[2]&1);}
static bool dual(const LqAvrTimer4Domain* d){return pwm(d) && (d->control[3]&1);}
static bool pending(const LqAvrTimer4Domain* d){return memcmp(d->ocr,d->active,sizeof(d->ocr))!=0;}
static bool domain_valid(const LqAvrTimer4Domain* d){
    return d->counter<1024 && d->phase<32768 && d->active[2]>=3 && d->active[2]<1024 && !(d->flags&0x1b);
}
static bool valid(const LqAvrTimer4* t){return t && t->half!=UINT64_MAX && t->high<4 && t->pending<=16 && !(t->mask&0x1b) && domain_valid(&t->logic) && domain_valid(&t->visible);}
static void transfer(LqAvrTimer4Domain* d){if(!(d->control[4]&128))memcpy(d->active,d->ocr,sizeof(d->active));}
static void tick(LqAvrTimer4Domain* d){
    const unsigned old=d->counter,top=d->active[2];const unsigned channels[]={0,1,3},bits[]={64,32,128};
    if(!d->block_compare)for(unsigned i=0;i<3;++i)if(old==d->active[channels[i]])d->flags|=(uint8_t)bits[i];
    d->block_compare=false;
    if(dual(d)){
        if(d->down){d->counter=(uint16_t)(old?old-1:1);if(!d->counter){d->down=false;d->flags|=4;transfer(d);}}
        else {d->counter=(uint16_t)((old+1)&1023);if(d->counter==top)d->down=true;else if(!d->counter){d->flags|=4;transfer(d);}}
    }else {
        d->counter=(uint16_t)(old==top?0:(old+1)&1023);
        if(!d->counter){d->flags|=4;if(pwm(d))transfer(d);}
    }
}
static void ticks(LqAvrTimer4Domain* d,uint64_t count){
    while(count){
        const unsigned period=dual(d)?2*d->active[2]:d->active[2]+1;
        const bool endpoint=!dual(d) || (d->down?d->counter!=0:d->counter!=d->active[2]);
        const bool stable=!d->block_compare && endpoint && d->counter<=d->active[2] && (!pending(d) || (d->control[4]&128));
        if(stable && count>=period){for(unsigned i=0;i<period;++i)tick(d);count%=period;}
        else {tick(d);--count;}
    }
}
static void move(LqAvrTimer4Domain* d,uint64_t at){
    uint64_t delta=at-d->half;unsigned div=divisor(d)*2;
    if(div)ticks(d,delta/div+((d->phase%div)+(delta%div))/div);
    d->phase=(uint16_t)((d->phase+delta%32768)%32768);d->half=at;
}
static void apply(LqAvrTimer4Domain* d,const LqAvrTimer4Write* w){
    const unsigned a=w->address,v=w->value;
    if(a==0x39)d->flags&=(uint8_t)~v;
    else if(a==0xbe){d->counter=(uint16_t)v;d->down=false;d->block_compare=true;}
    else if(a>=0xcf && a<=0xd2){unsigned ch=a-0xcf;d->ocr[ch]=(uint16_t)v;if(!pwm(d) && !(d->control[4]&128))d->active[ch]=(uint16_t)v;}
    else {
        const bool before_dual=dual(d),before_pwm=pwm(d);const unsigned slot=a-0xc0;
        d->control[slot]=(uint8_t)(slot==1?v&15:v);
        if(slot==1 && (v&64))d->phase=0;
        if(!pwm(d) && !(d->control[4]&128))transfer(d);
        if(before_dual!=dual(d))d->down=false;
        if(!before_pwm && pwm(d))transfer(d);
    }
}
static void advance_domain(LqAvrTimer4Domain* d,const LqAvrTimer4* t,uint64_t at){
    const uint64_t from=d->half;
    for(unsigned i=0;i<t->pending;++i)if(t->writes[i].at>from && t->writes[i].at<=at){move(d,t->writes[i].at);apply(d,&t->writes[i]);}
    move(d,at);
}
int lq_avr_timer4_init(LqAvrTimer4* t,const char* name){
    if(!t || !name)return -EINVAL;
    if(strcmp(name,"atmega32u4"))return -ENOTSUP;
    LqAvrTimer4 n={0};n.ocr[2]=255;n.logic.ocr[2]=n.logic.active[2]=255;n.logic.phase=1;n.visible=n.logic;*t=n;return 0;
}
int lq_avr_timer4_advance(LqAvrTimer4* t,uint64_t at){
    if(!valid(t))return -EINVAL;
    if(at<t->half || at==UINT64_MAX)return -ERANGE;
    LqAvrTimer4 n=*t;advance_domain(&n.visible,&n,at>3?at-3:0);advance_domain(&n.logic,&n,at);n.half=at;
    unsigned consumed=0;while(consumed<n.pending && n.writes[consumed].at<=n.visible.half)++consumed;
    if(consumed){n.pending=(uint8_t)(n.pending-consumed);memmove(n.writes,n.writes+consumed,n.pending*sizeof(n.writes[0]));memset(n.writes+n.pending,0,consumed*sizeof(n.writes[0]));}
    *t=n;return 0;
}
static bool mapped(uint16_t a){return a==0x39 || a==0x72 || (a>=0xbe && a<=0xc4) || (a>=0xcf && a<=0xd2) || a==0xd4;}
static int enqueue(LqAvrTimer4* t,unsigned a,unsigned v){
    if(t->half>=UINT64_MAX-6)return -ERANGE;
    if(t->pending==16)return -ENOSPC;
    LqAvrTimer4Write w={0};w.at=t->half+3;w.address=(uint16_t)a;w.value=(uint16_t)v;t->writes[t->pending++]=w;return 0;
}
int lq_avr_timer4_read(void* opaque,uint16_t a,uint64_t at,uint8_t* out){
    LqAvrTimer4* t=opaque;if(!valid(t) || !out)return -EINVAL;if(!mapped(a))return -ENOTSUP;
    LqAvrTimer4 n=*t;int r=lq_avr_timer4_advance(&n,at);if(r)return r;uint8_t v=0;
    if(a==0x39)v=n.visible.flags;
    else if(a==0x72)v=n.mask;
    else if(a==0xbe){v=(uint8_t)n.visible.counter;n.high=(uint8_t)(n.visible.counter>>8);}
    else if(a==0xbf)v=n.high;
    else if(a>=0xc0 && a<=0xc4)v=n.control[a-0xc0];
    else if(a>=0xcf && a<=0xd2){unsigned ch=a-0xcf;v=(uint8_t)n.ocr[ch];n.high=(uint8_t)(n.ocr[ch]>>8);}
    *t=n;*out=v;return 0;
}
int lq_avr_timer4_write(void* opaque,uint16_t a,uint8_t v,uint64_t at){
    LqAvrTimer4* t=opaque;if(!valid(t))return -EINVAL;if(!mapped(a))return -ENOTSUP;
    LqAvrTimer4 n=*t;int r=lq_avr_timer4_advance(&n,at);if(r)return r;
    if(a==0xbf){if(v&0xfc)return -ENOTSUP;n.high=v;}
    else if(a==0x72)n.mask=v&0xe4;
    else if(a==0xd4){if(v)return -ENOTSUP;}
    else {
        unsigned value=v;
        if(a==0x39)value=v&0xe4;
        else if(a==0xbe || (a>=0xcf && a<=0xd2)){
            value=((unsigned)n.high<<8)|v;
            if(a>=0xcf && a<=0xd2){if(a==0xd1 && value<3)value=3;n.ocr[a-0xcf]=(uint16_t)value;}
        }else {
            unsigned slot=a-0xc0;
            if((slot==0 && (v&0xf0)) || (slot==1 && (v&0xb0)) || (slot==2 && (v&0xfc)) || (slot==3 && (v&0xfe)) || (slot==4 && (v&0x7f)))return -ENOTSUP;
            if(slot==0 && (((v&8) && (v&2)) || ((v&4) && (v&1))))return -ENOTSUP;
            if(slot==2 && (v&3)==3)return -ENOTSUP;
            n.control[slot]=(uint8_t)(slot==0?v&3:slot==1?v&15:slot==2?v&1:v);
            value=slot==0?v&3:slot==2?v&1:v;
        }
        r=enqueue(&n,a,value);if(r)return r;
    }
    *t=n;return 0;
}
int lq_avr_timer4_irqs(const LqAvrTimer4* t,uint64_t* out){
    if(!valid(t) || !out)return -EINVAL;
    const unsigned bits[]={64,32,128,4};uint64_t levels=0;for(unsigned i=0;i<4;++i)if(t->visible.flags&t->mask&bits[i])levels|=UINT64_C(1)<<(37+i);*out=levels;return 0;
}
int lq_avr_timer4_accept_irq(LqAvrTimer4* t,unsigned line,uint64_t at){
    if(!valid(t))return -EINVAL;
    if(line<37 || line>40)return -ENOTSUP;
    const unsigned bits[]={64,32,128,4};LqAvrTimer4 n=*t;int r=lq_avr_timer4_advance(&n,at);if(r)return r;
    r=enqueue(&n,0x39,bits[line-37]);if(r)return r;*t=n;return 0;
}
int lq_avr_timer4_deadline(const LqAvrTimer4* t,uint64_t* out){
    if(!valid(t) || !out)return -EINVAL;
    uint64_t due=UINT64_MAX;
    for(unsigned i=0;i<t->pending;++i){const uint64_t at=t->writes[i].at;
        if(at>t->half && at<due)due=at;
        if(at<=UINT64_MAX-3 && at+3>t->half && at+3<due)due=at+3;
    }
    LqAvrTimer4Domain d=t->visible;const unsigned div=2*divisor(&d);
    if(div && d.flags!=0xe4){
        for(unsigned i=0;i<6144;++i){
            uint64_t delta=div-d.phase%div;if(delta>=UINT64_MAX-d.half)break;
            d.half+=delta;d.phase=(uint16_t)((d.phase+delta)%32768);tick(&d);
            if(d.flags!=t->visible.flags){if(d.half<=UINT64_MAX-3 && d.half+3>t->half && d.half+3<due)due=d.half+3;break;}
        }
    }
    *out=due;return 0;
}
