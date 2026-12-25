/* Independent conversion timeline, mux latching, byte locks and IRQ flags.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "adc.h"
#include <errno.h>
#include <string.h>
static unsigned divisor(const LqAvrAdc* s){unsigned p=s->control&7;return 1u<<(p?p:1);}
static bool selection(const LqAvrAdc* s,uint8_t mux){unsigned ch=mux&15;return (mux>>6)!=2 && (s->leonardo || (!(mux&0x10) && (ch<6 || ch==14 || ch==15)));}
static bool convertible(const LqAvrAdc* s,uint8_t mux,uint8_t b){
    unsigned ch=(mux&31)|(b&32);
    return selection(s,mux) && (mux>>6)!=0 && (!s->leonardo || ch<2 || (ch>=4 && ch<=7) || ch==30 || ch==31 || (ch>=32 && ch<=37));
}
static uint64_t plus(uint64_t a,uint64_t b){return b>=UINT64_MAX-a?UINT64_MAX:a+b;}
static uint64_t deadline(const LqAvrAdc* s){return s->stage==1?s->start_due:s->stage==2?s->sample_due:s->stage==3?s->finish_due:UINT64_MAX;}
static bool valid(const LqAvrAdc* s){
    return s && s->cycle!=UINT64_MAX && s->stage<=3 && s->phase<128 && selection(s,s->mux) &&
        !(s->didr&(s->leonardo?0x0c:0xc0)) && !(s->didr2&0xc0) && !(s->control_b&0xdf) && s->result<1024 && s->held<1024 &&
        ((s->control&64)!=0)==(s->stage!=0) && (!s->stage || ((s->control&128) && convertible(s,s->selected,s->selected_b))) &&
        (deadline(s)==UINT64_MAX || deadline(s)>s->cycle);
}
int lq_avr_adc_init(LqAvrAdc* s,const char* name){
    if(!s || !name)return -EINVAL;
    if(strcmp(name,"atmega328p") && strcmp(name,"atmega32u4"))return -ENOTSUP;
    LqAvrAdc n={0};n.leonardo=!strcmp(name,"atmega32u4");n.cold=true;n.start_due=n.sample_due=n.finish_due=UINT64_MAX;*s=n;return 0;
}
static uint16_t quantize(const LqAvrAdc* s){
    unsigned ch=s->leonardo?((s->selected&31)|(s->selected_b&32)):(s->selected&15);
    if(s->leonardo && ch>=32)ch-=24;
    uint32_t uv=ch<(s->leonardo?14u:6u)?s->input_uv[ch]:ch==(s->leonardo?30u:14u)?1100000:0;
    uint32_t ref=(s->selected>>6)==1?5000000:s->leonardo?2560000:1100000;uint64_t code=(uint64_t)uv*(s->leonardo?1023u:1024u)/ref;
    return (uint16_t)(code>1023?1023:code);
}
static void begin(LqAvrAdc* s,uint64_t at){
    const unsigned d=divisor(s);s->selected=s->mux;s->selected_b=s->control_b;s->first_active=s->cold;s->cold=false;
    s->sample_due=plus(at,(s->first_active?27u:3u)*(d/2));
    s->finish_due=plus(at,(s->first_active?25u:13u)*d);s->start_due=UINT64_MAX;s->held=0;s->stage=2;
}
int lq_avr_adc_advance(LqAvrAdc* s,uint64_t at){
    if(!valid(s))return -EINVAL;
    if(at<s->cycle || at==UINT64_MAX)return -ERANGE;
    LqAvrAdc n=*s;const uint64_t delta=at-n.cycle;
    if(n.control&128)n.phase=(uint8_t)((n.phase+delta%128)%128);else n.phase=0;
    while(deadline(&n)!=UINT64_MAX && deadline(&n)<=at){
        if(n.stage==1){if(!convertible(&n,n.mux,n.control_b))return -ENOTSUP;begin(&n,n.start_due);}
        else if(n.stage==2){
            if((n.control&32) && !n.first_active && n.selected==n.mux && n.selected_b==n.control_b && n.finish_due<=at){
                /* No MMIO or input change inside this span: every completed
                 * normal period has the same sampled code and mux. */
                const uint64_t period=13u*divisor(&n),last=n.finish_due+((at-n.finish_due)/period)*period;
                if(!n.locked)n.result=quantize(&n);
                n.control|=16;begin(&n,last);
            }else {n.held=quantize(&n);n.stage=3;}
        }else {
            if(!n.locked)n.result=n.held;
            n.control|=16;
            if(n.control&32){if(!convertible(&n,n.mux,n.control_b))return -ENOTSUP;begin(&n,n.finish_due);}
            else {n.control&=0xbf;n.stage=0;n.sample_due=n.finish_due=UINT64_MAX;}
        }
    }
    n.cycle=at;*s=n;return 0;
}
int lq_avr_adc_inputs_at(LqAvrAdc* s,const uint32_t uv[6],uint64_t at){
    if(!valid(s) || s->leonardo)return -EINVAL;
    return lq_avr_adc_channels_at(s,uv,6,at);
}
int lq_avr_adc_channels_at(LqAvrAdc* s,const uint32_t* uv,unsigned count,uint64_t at){
    if(!valid(s) || !uv || count!=(s->leonardo?14u:6u))return -EINVAL;
    if(at<s->cycle || at==UINT64_MAX)return -ERANGE;
    LqAvrAdc n=*s;int status=0;
    if(at>n.cycle)status=lq_avr_adc_advance(&n,at-1);
    if(status)return status;
    memcpy(n.input_uv,uv,count*sizeof(*uv));status=lq_avr_adc_advance(&n,at);if(status)return status;
    *s=n;return 0;
}
static bool mapped(const LqAvrAdc* s,uint16_t a){return (a>=0x78 && a<=0x7c) || a==0x7e || (s->leonardo && a==0x7d);}
int lq_avr_adc_read(void* opaque,uint16_t a,uint64_t at,uint8_t* out){
    LqAvrAdc* s=opaque;if(!valid(s) || !out)return -EINVAL;if(!mapped(s,a))return -ENOTSUP;
    LqAvrAdc n=*s;int status=lq_avr_adc_advance(&n,at);if(status)return status;uint8_t value=0;
    uint16_t data=(uint16_t)(n.mux&32?n.result<<6:n.result);
    switch(a){case 0x78:value=(uint8_t)data;n.locked=true;break;case 0x79:value=(uint8_t)(data>>8);n.locked=false;break;
    case 0x7a:value=n.control;break;case 0x7b:value=n.control_b;break;case 0x7c:value=n.mux;break;case 0x7d:value=n.didr2;break;case 0x7e:value=n.didr;break;default:break;}
    *s=n;*out=value;return 0;
}
int lq_avr_adc_write(void* opaque,uint16_t a,uint8_t v,uint64_t at){
    LqAvrAdc* s=opaque;if(!valid(s))return -EINVAL;if(!mapped(s,a))return -ENOTSUP;
    LqAvrAdc n=*s;int status=lq_avr_adc_advance(&n,at);if(status)return status;
    if(a==0x7a){
        const uint8_t old=n.control;const unsigned p=v&7,new_div=1u<<(p?p:1);
        if(n.stage && (v&128) && divisor(&n)!=new_div)return -ENOTSUP;
        uint8_t flag=(uint8_t)((old&16)&~v);n.control=(uint8_t)((v&0xaf)|flag|(old&64));
        if(!(v&128)){n.control&=0xbf;n.stage=0;n.phase=0;n.cold=true;n.start_due=n.sample_due=n.finish_due=UINT64_MAX;}
        else {
            if(!(old&128)){n.phase=0;n.cold=true;}
            if(!n.stage && (v&64)){
                if(!convertible(&n,n.mux,n.control_b))return -ENOTSUP;
                n.selected=n.mux;n.selected_b=n.control_b;uint64_t wait=divisor(&n)-((n.phase+divisor(&n)/2)%divisor(&n));n.start_due=plus(at,wait);
                if(n.start_due==UINT64_MAX || plus(n.start_due,(n.cold?25u:13u)*divisor(&n))==UINT64_MAX)return -ERANGE;
                n.control|=64;n.stage=1;
            }
        }
    }else if(a==0x7b){if(v&~(n.leonardo?32u:0u))return -ENOTSUP;if(n.stage && !convertible(&n,n.mux,v))return -ENOTSUP;n.control_b=v;}
    else if(a==0x7c){if(!selection(&n,v) || (n.stage && !convertible(&n,v,n.control_b)))return -ENOTSUP;n.mux=v;}
    else if(a==0x7e)n.didr=v&(n.leonardo?0xf3:0x3f);
    else if(a==0x7d)n.didr2=v&0x3f;
    if(!valid(&n))return -ENOTSUP;
    *s=n;return 0;
}
int lq_avr_adc_irqs(const LqAvrAdc* s,uint64_t* out){
    if(!valid(s) || !out)return -EINVAL;
    *out=(s->control&24)==24?UINT64_C(1)<<(s->leonardo?28:20):0;return 0;
}
int lq_avr_adc_accept_irq(LqAvrAdc* s,unsigned line,uint64_t at){
    if(!valid(s))return -EINVAL;
    if(line!=(s->leonardo?28u:20u))return -ENOTSUP;
    LqAvrAdc n=*s;int status=lq_avr_adc_advance(&n,at);if(status)return status;
    n.control&=0xef;*s=n;return 0;
}
int lq_avr_adc_deadline(const LqAvrAdc* s,uint64_t* out){if(!valid(s) || !out)return -EINVAL;*out=deadline(s);return 0;}
