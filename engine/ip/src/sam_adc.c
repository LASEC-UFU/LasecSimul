/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/sam_adc.h"
#include <string.h>
#define DRDY (UINT32_C(1)<<24)
#define GOVRE (UINT32_C(1)<<25)
#define IRQ_MASK (UINT32_C(0x7fff)|DRDY|GOVRE)
#define TAG (UINT32_C(1)<<24)
#define USEQ (UINT32_C(1)<<31)
#define LOWRES UINT32_C(16)
static bool busy(const LqSamAdc *s){return s->finishing<s->count;}
bool lq_sam_adc_init(LqSamAdc *s,uint64_t origin,uint32_t reference_uv){
    if(!s || !reference_uv || origin==UINT64_MAX)return false;
    memset(s,0,sizeof(*s));s->now=origin;s->reference_uv=reference_uv;s->acr=0x100;return true;
}
uint64_t lq_sam_adc_deadline(const LqSamAdc *s){
    if(!s || !busy(s))return UINT64_MAX;
    const uint64_t finish=s->finish_due[s->finishing];
    return s->sampling<s->count && s->sample_due[s->sampling]<finish?s->sample_due[s->sampling]:finish;
}
bool lq_sam_adc_irq(const LqSamAdc *s){return s && (s->status&s->imr&IRQ_MASK)!=0;}
bool lq_sam_adc_advance(LqSamAdc *s,uint64_t now){
    if(!s || now<s->now || now==UINT64_MAX)return false;
    while(lq_sam_adc_deadline(s)<=now){
        if(s->sampling<s->count && s->sample_due[s->sampling]<=s->finish_due[s->finishing]){
            const unsigned i=s->sampling++,ch=s->order[i],bits=(s->mr&LOWRES)?10:12;
            uint64_t code=((uint64_t)s->input_uv[ch]<<bits)/s->reference_uv;
            const uint32_t maximum=(1u<<bits)-1;
            s->sampled[i]=(uint16_t)(code>maximum?maximum:code);
        }else{
            const unsigned i=s->finishing++,ch=s->order[i];const uint32_t mask=1u<<ch;
            if(s->status&mask)s->over|=mask;
            if(s->status&DRDY)s->status|=GOVRE;
            s->last_channel=(uint8_t)ch;
            s->data[ch]=s->sampled[i];s->last=s->data[ch]|((s->emr&TAG)?ch<<12:0);
            s->status|=mask|DRDY;
        }
    }
    s->now=now;return true;
}
bool lq_sam_adc_clock(LqSamAdc *s,bool enabled,uint64_t hz,uint64_t now){
    if(!s || !hz || hz>84000000)return false;
    LqSamAdc n=*s;if(!lq_sam_adc_advance(&n,now))return false;
    if(busy(&n) && (n.clock_enabled!=enabled || n.mck_hz!=hz))return false;
    n.clock_enabled=enabled;n.mck_hz=hz;*s=n;return true;
}
bool lq_sam_adc_inputs_at(LqSamAdc *s,const uint32_t uv[15],uint64_t now){
    if(!s || !uv || now<s->now || now==UINT64_MAX)return false;
    LqSamAdc n=*s;
    /* Accepted electrical phase precedes sampling at the same timestamp. */
    if(now>n.now && !lq_sam_adc_advance(&n,now-1))return false;
    memcpy(n.input_uv,uv,sizeof(n.input_uv));
    if(!lq_sam_adc_advance(&n,now))return false;
    *s=n;return true;
}
bool lq_sam_adc_input_at(LqSamAdc *s,unsigned ch,uint32_t uv,uint64_t now){
    if(!s || ch>=15)return false;
    uint32_t inputs[15];memcpy(inputs,s->input_uv,sizeof(inputs));inputs[ch]=uv;
    return lq_sam_adc_inputs_at(s,inputs,now);
}
static bool timestamp(const LqSamAdc *s,uint64_t cycles,uint64_t *result){
    const uint64_t ticks=cycles*2*(((s->mr>>8)&255)+1);
    const uint64_t numerator=ticks*UINT64_C(1000000000);
    const uint64_t ns=numerator/s->mck_hz+(numerator%s->mck_hz!=0);
    if(ns>=UINT64_MAX-s->now)return false;
    *result=s->now+ns;return true;
}
static bool start(LqSamAdc *s){
    static const unsigned startup[]={0,8,16,24,64,80,96,112,512,576,640,704,768,832,896,960};
    if(busy(s))return true; /* triggers while converting are ignored */
    if(!s->channels)return true;
    if(!s->clock_enabled || !s->mck_hz)return false;
    const unsigned div=2*(((s->mr>>8)&255)+1);
    if(s->mck_hz<(uint64_t)div*1000000 || s->mck_hz>(uint64_t)div*22000000)return false;
    s->count=s->sampling=s->finishing=0;
    for(unsigned i=0;i<16;++i)if(s->channels&(1u<<i)){
        const unsigned ch=(s->mr&USEQ)?(s->seq[i/8]>>(4*(i%8)))&15:i;
        if(ch==15)return false; /* temperature domain absent */
        s->order[s->count++]=(uint8_t)ch;
    }
    const unsigned tracking=((s->mr>>24)&15)+1,transfer=2*((s->mr>>28)&3)+3;
    const unsigned startup_cycles=s->warm?0:startup[(s->mr>>16)&15];
    uint64_t sample=tracking>startup_cycles?tracking:startup_cycles;
    uint64_t finish=sample+transfer+20;
    for(unsigned i=0;i<s->count;++i){
        if(!timestamp(s,sample,&s->sample_due[i]) || !timestamp(s,finish,&s->finish_due[i]))return false;
        /* Next track starts when the current conversion starts. */
        sample=finish-20+tracking;finish+=transfer+20;
    }
    s->warm=true;return true;
}
static bool protected_register(uint32_t o){
    return o==4 || o==8 || o==12 || o==0x10 || o==0x14 ||
        o==0x40 || o==0x44 || o==0x48 || o==0x4c || o==0x94;
}
static bool write(LqSamAdc *s,uint32_t o,uint32_t v){
    if(s->wp && protected_register(o)){s->wpsr=1|(o<<8);return true;}
    switch(o){
    case 0:
        if(v&~3u)return false;
        if(v&1){const uint64_t now=s->now,hz=s->mck_hz;const bool clock=s->clock_enabled;
            uint32_t inputs[15];memcpy(inputs,s->input_uv,sizeof(inputs));
            if(!lq_sam_adc_init(s,now,s->reference_uv))return false;
            s->mck_hz=hz;s->clock_enabled=clock;memcpy(s->input_uv,inputs,sizeof(inputs));}
        return !(v&2) || start(s);
    case 4:
        /* Timing, resolution, optional sequence. No active analog change. */
        if(v&~UINT32_C(0xbf3fff10) || busy(s))return false;
        s->mr=v;return true;
    case 8:case 12:if(busy(s))return false;s->seq[(o-8)/4]=v;return true;
    case 0x10:case 0x14:
        if(busy(s))return false;
        if(o==0x10)s->channels|=v&0xffff;else s->channels&=~(v&0xffff);return true;
    case 0x24:if(v&~IRQ_MASK)return false;s->imr|=v;return true;
    case 0x28:s->imr&=~v;return true;
    case 0x40:if(v&~TAG || busy(s))return false;s->emr=v;return true;
    case 0x44:return v==0 && !busy(s); /* comparator remains reset/inactive */
    case 0x48:
        if(busy(s))return false;
        /* Both 00 and 01 mean gain one in single-ended mode. */
        if(v&UINT32_C(0xaaaaaaaa))return false;
        s->cgr=v;return true;
    case 0x4c:return v==0 && !busy(s);
    case 0x94:if(v&~UINT32_C(0x300) || busy(s))return false;s->acr=v;return true;
    case 0xe4:if((v>>8)==0x414443){s->wp=(v&1)!=0;s->wpsr=0;}return true;
    /* PDC reset/disabled configuration is legal; no DMA transfer is invented. */
    case 0x100:case 0x104:case 0x110:case 0x114:return v==0;
    case 0x120:return !(v&~UINT32_C(0x202));
    default:return false;
    }
}
bool lq_sam_adc_write(LqSamAdc *s,uint32_t o,unsigned size,uint32_t v,uint64_t now){
    if(!s || size!=4 || (o&3))return false;
    LqSamAdc n=*s;if(!lq_sam_adc_advance(&n,now) || !write(&n,o,v))return false;*s=n;return true;
}
bool lq_sam_adc_read(LqSamAdc *s,uint32_t o,unsigned size,uint32_t *v,uint64_t now){
    if(!s || !v || size!=4 || (o&3))return false;
    LqSamAdc n=*s;if(!lq_sam_adc_advance(&n,now))return false;uint32_t value;
    switch(o){
    case 4:value=n.mr;break;
    case 8:case 12:value=n.seq[(o-8)/4];break;
    case 0x18:value=n.channels;break;
    case 0x20:value=n.last;n.status&=~(DRDY|(1u<<n.last_channel));break;
    case 0x2c:value=n.imr;break;
    case 0x30:value=n.status;n.status&=~GOVRE;break;
    case 0x3c:value=n.over;n.over=0;break;
    case 0x40:value=n.emr;break;
    case 0x44:value=n.cwr;break;
    case 0x48:value=n.cgr;break;
    case 0x4c:value=0;break;
    case 0x94:value=n.acr;break;
    case 0xe4:value=n.wp?1:0;break;
    case 0xe8:value=n.wpsr;n.wpsr=0;break;
    case 0x100:case 0x104:case 0x110:case 0x114:case 0x124:value=0;break;
    default:
        if(o<0x50 || o>0x8c)return false;
        {const unsigned ch=(o-0x50)/4;value=n.data[ch];n.status&=~(1u<<ch);}break;
    }
    *s=n;*v=value;return true;
}
