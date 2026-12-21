/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_gpio.h"
#include <string.h>
void lq_st_gpio_reset(LqStGpio *g) {
    if (!g) return;
    const LqStGpioConfig reset=g->reset; const uint16_t pads=g->pads;
    memset(g,0,sizeof(*g));g->reset=reset;g->pads=pads;
    g->moder=reset.moder;g->ospeedr=reset.ospeedr;g->pupdr=reset.pupdr;
}
void lq_st_gpio_init(LqStGpio *g,LqStGpioConfig reset) {
    if (!g) return;
    memset(g,0,sizeof(*g));g->reset=reset;lq_st_gpio_reset(g);
}
void lq_st_gpio_input(LqStGpio *g,unsigned pin,bool level) {
    if (!g || pin>=16) return;
    const uint16_t mask=(uint16_t)(1u<<pin);
    g->pads=(uint16_t)((g->pads & ~mask) | (level?mask:0));
}
LqStGpioPad lq_st_gpio_pad(const LqStGpio *g,unsigned pin) {
    LqStGpioPad p={0};if (!g || pin>=16) return p;
    const unsigned mode=(g->moder>>(pin*2))&3;
    p.high=((g->odr>>pin)&1)!=0;
    p.enabled=mode==1 && !(((g->otyper>>pin)&1) && p.high);
    p.pull=mode==3?0:(g->pupdr>>(pin*2))&3;
    if (p.pull==3) p.pull=0; /* Reserved encoding has no modeled resistor. */
    return p;
}
static bool access_ok(uint32_t offset,unsigned size) {
    return (size==1 || size==2 || size==4) && offset%size==0 &&
           offset<=0x27 && size<=4-(offset&3) && ((offset&~3u)!=0x1c || size==4);
}
static uint32_t bits(const LqStGpio *g,unsigned width,unsigned start) {
    uint32_t mask=0;if (!g->locked) return 0;
    for (unsigned i=0;i<32/width;++i) if ((g->lock_bits>>(i+start))&1)
        mask|=((1u<<width)-1)<<(i*width);
    return mask;
}
bool lq_st_gpio_read(LqStGpio *g,uint32_t offset,unsigned size,uint32_t *value) {
    if (!g || !value || !access_ok(offset,size)) return false;
    uint32_t v=0;
    switch (offset&~3u) {
    case 0: v=g->moder;break;
    case 4: v=g->otyper;break;
    case 8: v=g->ospeedr;break;
    case 12:v=g->pupdr;break;
    case 16:
        for (unsigned i=0;i<16;++i) if (((g->moder>>(i*2))&3)!=3) v|=g->pads&(1u<<i);
        break;
    case 20:v=g->odr;break;
    case 24:break; /* BSRR is write-only, reads zero. */
    case 28:
        v=g->lock_bits | (g->locked?0x10000u:0);
        if (g->lock_step==3) {g->locked=true;g->lock_step=0;}
        else if (!g->locked) g->lock_step=0;
        break;
    case 32:v=g->afr[0];break;
    case 36:v=g->afr[1];break;
    default:return false;
    }
    *value=(v>>((offset&3)*8)) & (size==4?UINT32_MAX:(1u<<(size*8))-1);return true;
}
bool lq_st_gpio_write(LqStGpio *g,uint32_t offset,unsigned size,uint32_t value) {
    if (!g || !access_ok(offset,size)) return false;
    const uint32_t mask=(size==4?UINT32_MAX:(1u<<(size*8))-1)<<((offset&3)*8);
    const uint32_t v=(value<<((offset&3)*8))&mask;
    uint32_t *target=NULL,allowed=mask;
    switch (offset&~3u) {
    case 0:target=&g->moder;allowed &= ~bits(g,2,0);break;
    case 4:target=&g->otyper;allowed &= 0xffffu & ~bits(g,1,0);break;
    case 8:target=&g->ospeedr;allowed &= ~bits(g,2,0);break;
    case 12:target=&g->pupdr;allowed &= ~bits(g,2,0);break;
    case 16:return true; /* IDR is read-only. */
    case 20:target=&g->odr;allowed &= 0xffff;break;
    case 24:g->odr=((g->odr & ~(v>>16)) | (v&0xffff)) & 0xffff;return true;
    case 28:
        if (g->locked) return true;
        if (g->lock_step==0) {g->lock_bits=(uint16_t)v;g->lock_step=(v&0x10000)?1:0;}
        else if ((uint16_t)v==g->lock_bits &&
                 ((g->lock_step==1 && !(v&0x10000)) || (g->lock_step==2 && (v&0x10000)))) ++g->lock_step;
        else g->lock_step=0;
        return true;
    case 32:target=&g->afr[0];allowed &= ~bits(g,4,0);break;
    case 36:target=&g->afr[1];allowed &= ~bits(g,4,8);break;
    default:return false;
    }
    *target=(*target & ~allowed) | (v & allowed);return true;
}
