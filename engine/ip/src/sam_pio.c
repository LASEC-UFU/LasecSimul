/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/sam_pio.h"
#include <string.h>
static uint32_t active_levels(const LqSamPio *s) {
    return s->aimmr & ~s->elsr & ~(s->pdsr ^ s->frlhsr) & s->config.pins;
}
bool lq_sam_pio_init(LqSamPio *s,LqSamPioConfig c) {
    if(!s || !c.pins || ((c.fixed_pio|c.reset_psr|c.reset_odsr)&~c.pins))return false;
    memset(s,0,sizeof(*s));s->config=c;lq_sam_pio_reset(s);return true;
}
void lq_sam_pio_reset(LqSamPio *s) {
    const LqSamPioConfig c=s->config;memset(s,0,sizeof(*s));s->config=c;
    s->psr=c.reset_psr|c.fixed_pio;s->odsr=c.reset_odsr;
}
void lq_sam_pio_clock(LqSamPio *s,bool enabled){s->clock=enabled;}
void lq_sam_pio_sample(LqSamPio *s,uint32_t pads) {
    if(!s->clock)return;
    pads&=s->config.pins;
    const uint32_t changed=pads^s->pdsr;
    const uint32_t selected_edges=changed & ~(pads^s->frlhsr);
    s->pdsr=pads;
    s->isr|=(changed&~s->aimmr)|(selected_edges&s->aimmr&s->elsr)|active_levels(s);
}
bool lq_sam_pio_irq(const LqSamPio *s){return (s->isr&s->imr)!=0;}
LqSamPioPad lq_sam_pio_pad(const LqSamPio *s,unsigned pin) {
    LqSamPioPad p={false,false,false};if(pin>=32)return p;
    const uint32_t bit=UINT32_C(1)<<pin;if(!(s->config.pins&bit))return p;
    p.high=(s->odsr&bit)!=0;
    p.enabled=(s->psr&s->osr&bit)!=0 && (!(s->mdsr&bit) || !p.high);
    p.pullup=(s->pusr&bit)==0;return p;
}
bool lq_sam_pio_read(LqSamPio *s,uint32_t offset,unsigned size,uint32_t *v) {
    if(!s || !v || size!=4 || (offset&3))return false;
    uint32_t value;
    switch(offset){
    case 0x08:value=s->psr;break;
    case 0x18:value=s->osr;break;
    case 0x28:case 0x88:case 0x8c:case 0xe0:value=0;break;
    case 0x38:value=s->odsr;break;
    case 0x3c:value=s->pdsr;break;
    case 0x48:value=s->imr;break;
    case 0x4c:value=s->isr;s->isr=s->clock?active_levels(s):0;break;
    case 0x58:value=s->mdsr;break;
    case 0x68:value=s->pusr;break;
    case 0x70:value=s->absr;break;
    case 0xa8:value=s->owsr;break;
    case 0xb8:value=s->aimmr;break;
    case 0xc8:value=s->elsr;break;
    case 0xd8:value=s->frlhsr;break;
    case 0xe4:value=s->wp?1:0;break;
    case 0xe8:value=s->wpsr;s->wpsr=0;break;
    default:return false;
    }
    *v=value;return true;
}
static bool protected_register(uint32_t o) {
    switch(o){
    case 0x00:case 0x04:case 0x10:case 0x14:case 0x20:case 0x24:
    case 0x50:case 0x54:case 0x60:case 0x64:case 0x70:case 0xa0:case 0xa4:return true;
    default:return false;
    }
}
bool lq_sam_pio_write(LqSamPio *s,uint32_t o,unsigned size,uint32_t value) {
    if(!s || size!=4 || (o&3))return false;
    if(s->wp && protected_register(o)){s->wpsr=1|(o<<8);return true;}
    const uint32_t v=value&s->config.pins;
    switch(o){
    case 0x00:s->psr|=v;break;
    case 0x04:s->psr&=~(v&~s->config.fixed_pio);break;
    case 0x10:s->osr|=v;break;
    case 0x14:s->osr&=~v;break;
    case 0x20:if(v)return false;break; /* Filters not implemented. */
    case 0x24:case 0x80:break;
    case 0x84:case 0x8c:if(value)return false;break;
    case 0x30:s->odsr|=v;break;
    case 0x34:s->odsr&=~v;break;
    case 0x38:s->odsr=(s->odsr&~s->owsr)|(v&s->owsr);break;
    case 0x40:s->imr|=v;break;
    case 0x44:s->imr&=~v;break;
    case 0x50:s->mdsr|=v;break;
    case 0x54:s->mdsr&=~v;break;
    case 0x60:s->pusr|=v;break;
    case 0x64:s->pusr&=~v;break;
    case 0x70:s->absr=v;break;
    case 0xa0:s->owsr|=v;break;
    case 0xa4:s->owsr&=~v;break;
    case 0xb0:s->aimmr|=v;break;
    case 0xb4:s->aimmr&=~v;break;
    case 0xc0:s->elsr|=v;break;
    case 0xc4:s->elsr&=~v;break;
    case 0xd0:s->frlhsr&=~v;break;
    case 0xd4:s->frlhsr|=v;break;
    case 0xe4:if((value>>8)==0x50494f){s->wp=(value&1)!=0;s->wpsr=0;}break;
    default:return false;
    }
    return true;
}
