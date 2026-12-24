/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/sam_pmc.h"
#include <string.h>
#define XTAL (UINT32_C(1))
#define LOCK (UINT32_C(2))
#define MCK (UINT32_C(8))
#define SELECT (UINT32_C(1)<<16)
#define RC (UINT32_C(1)<<17)
#define IRQ_MASK (XTAL|LOCK|MCK|SELECT|RC)
#define PIO_MASK (UINT32_C(15)<<11)
#define LOCKU (UINT32_C(1)<<6)
#define UPLLEN (UINT32_C(1)<<16)
#define USB_GATE (UINT32_C(1)<<5)
#define UOTGHS_GATE (UINT32_C(1)<<8)
static uint64_t due(uint64_t now,uint64_t cycles){
    const uint64_t delay=cycles*31250;
    return delay>=UINT64_MAX-now?UINT64_MAX:now+delay;
}
static bool rate(const LqSamPmc *s,uint64_t *hz){
    static const unsigned divisors[]={1,2,4,8,16,32,64,3};
    uint64_t source;
    switch(s->mckr&3){
    case 0:source=32000;break;
    case 1:source=s->main_hz;break;
    case 2:if(!(s->sr&LOCK))return false;source=s->pll_hz;break;
    default:return false;
    }
    const unsigned divisor=divisors[(s->mckr>>4)&7]*((s->mckr&0x1000)?2:1);
    /* PLLADIV2 applies only to the PLLA source. */
    const unsigned actual=(s->mckr&3)==2?divisor:divisors[(s->mckr>>4)&7];
    if(!source || source%actual || source/actual>84000000)return false;
    *hz=source/actual;return true;
}
void lq_sam_pmc_init(LqSamPmc *s,uint64_t origin){
    memset(s,0,sizeof(*s));s->mor=1;s->pllar=0x3f00;s->mckr=1;s->sr=0x10008;
    s->now=origin;s->hz=s->main_hz=4000000;
    s->xtal_due=s->select_due=s->pll_due=s->mck_due=UINT64_MAX;
    s->upll_due=UINT64_MAX;
}
void lq_sam_pmc_init_usb(LqSamPmc *s,uint64_t origin){
    lq_sam_pmc_init(s,origin);s->usb_profile=true;s->uckr=0x10200800;
}
void lq_sam_pmc_init_adc(LqSamPmc *s,uint64_t origin){
    lq_sam_pmc_init_usb(s,origin);s->adc_profile=true;
}
void lq_sam_pmc_init_uart(LqSamPmc *s,uint64_t origin){
    lq_sam_pmc_init_adc(s,origin);s->uart_profile=true;
}
bool lq_sam_pmc_utmi_ready(const LqSamPmc *s){return s && s->usb_profile && (s->uckr&UPLLEN) && (s->sr&LOCKU);}
uint64_t lq_sam_pmc_usb_hz(const LqSamPmc *s){
    if(!s || !s->usb_profile || !(s->scsr&USB_GATE))return 0;
    const uint64_t source=(s->usb&1)?(lq_sam_pmc_utmi_ready(s)?480000000:0):((s->sr&LOCK)?s->pll_hz:0);
    const unsigned divisor=((s->usb>>8)&15)+1;
    return source%divisor?0:source/divisor;
}
uint64_t lq_sam_pmc_deadline(const LqSamPmc *s){
    uint64_t v=s->xtal_due;
    if(s->select_due<v)v=s->select_due;
    if(s->pll_due<v)v=s->pll_due;
    if(s->mck_due<v)v=s->mck_due;
    if(s->upll_due<v)v=s->upll_due;
    return v;
}
bool lq_sam_pmc_advance(LqSamPmc *s,uint64_t now){
    if(!s || now<s->now)return false;
    LqSamPmc n=*s;n.now=now;
    if(n.xtal_due!=UINT64_MAX && now>=n.xtal_due){n.sr|=XTAL;n.xtal_due=UINT64_MAX;}
    if(n.select_due!=UINT64_MAX && now>=n.select_due){
        if((n.mor&(1u<<24)) && !(n.sr&XTAL))return false;
        n.main_hz=(n.mor&(1u<<24))?12000000:4000000;n.sr|=SELECT;n.select_due=UINT64_MAX;
        if((n.mckr&3)==1 && !rate(&n,&n.hz))return false;
    }
    if(n.pll_due!=UINT64_MAX && now>=n.pll_due){n.sr|=LOCK;n.pll_due=UINT64_MAX;}
    if(n.upll_due!=UINT64_MAX && now>=n.upll_due){n.sr|=LOCKU;n.upll_due=UINT64_MAX;}
    if(n.mck_due!=UINT64_MAX && now>=n.mck_due){
        if(!rate(&n,&n.hz))return false;
        n.sr|=MCK;n.mck_due=UINT64_MAX;
    }
    *s=n;return true;
}
bool lq_sam_pmc_read(const LqSamPmc *s,uint32_t o,unsigned size,uint32_t *v){
    if(!s || !v || size!=4 || (o&3))return false;
    switch(o){
    case 0x08:*v=s->usb_profile?s->scsr:1;return true;
    case 0x18:*v=s->pcsr;return true;
    case 0x1c:if(!s->usb_profile)return false;*v=s->uckr;return true;
    case 0x20:*v=s->mor;return true;
    case 0x28:*v=s->pllar;return true;
    case 0x30:*v=s->mckr;return true;
    case 0x38:if(!s->usb_profile)return false;*v=s->usb;return true;
    case 0x68:*v=s->sr;return true;
    case 0x6c:*v=s->imr;return true;
    case 0xe4:*v=s->wp?1:0;return true;
    case 0xe8:*v=s->wpsr;return true;
    case 0x108:*v=s->pcsr1;return true;
    default:return false;
    }
}
static bool write(LqSamPmc *n,uint32_t o,uint32_t v){
    const bool usb_protected=n->usb_profile && (o==0 || o==4 || o==0x10 || o==0x14 || o==0x1c || o==0x38 || o==0x100 || o==0x104);
    if(n->wp && (o==0x20 || o==0x28 || o==0x30 || usb_protected)){
        n->wpsr=1|(o<<8);return true;
    }
    switch(o){
    case 0:case 4:
        if(!n->usb_profile || (v&~USB_GATE))return false;
        if(o==0)n->scsr|=v;else n->scsr&=~v;return true;
    case 0x10:case 0x14:
        if(v&~(PIO_MASK|(n->uart_profile?UINT32_C(1)<<8:0)))return false;
        if(o==0x10)n->pcsr|=v;else n->pcsr&=~v;return true;
    case 0x1c:
        if(!n->usb_profile || (v&~UINT32_C(0x10f10800)))return false;
        if(v&UPLLEN){
            if(!(n->sr&XTAL) || !(n->mor&1) || (n->mor&2))return false;
            n->upll_due=due(n->now,((v>>20)&15)*8);
        }else n->upll_due=UINT64_MAX;
        n->sr&=~LOCKU;n->uckr=(v&0x00f10000)|0x10000800;return true;
    case 0x20:{
        if(((v>>16)&255)!=0x37)return true;
        const uint32_t mask=0x0100ff0b;
        if(v&~(mask|0x00ff0000) || (v&3)==3 || !(v&8))return false;
        /* This profile keeps RC running at 4 MHz; loss and retuning would
         * require modeling stopped native clocks, not assigning a fake rate. */
        const uint32_t mor=v&mask;
        if(n->usb_profile && (n->uckr&UPLLEN) && ((mor^n->mor)&3))return false;
        if((n->mckr&3)==2 && ((mor^n->mor)&0x01000003))return false;
        if(((mor^n->mor)&0x01000003) && (n->pllar&255) && ((n->pllar>>16)&0x7ff))return false;
        if((mor&3) && !(n->sr&XTAL) && n->xtal_due==UINT64_MAX)
            n->xtal_due=due(n->now,(mor&2)?0:((mor>>8)&255)*8);
        if(!(mor&3)){if(n->main_hz==12000000)return false;n->sr&=~XTAL;n->xtal_due=UINT64_MAX;}
        if((mor^n->mor)&(1u<<24)){
            if((mor&(1u<<24)) && !(n->sr&XTAL))return false;
            n->sr&=~SELECT;n->select_due=due(n->now,1);
        }
        n->sr|=RC;n->mor=mor;return true;
    }
    case 0x28:{
        if(!(v&(1u<<29)) || (v&~0x27ff3fff) || (n->mckr&3)==2)return false;
        const unsigned div=v&255,mul=(v>>16)&0x7ff;
        if(n->select_due!=UINT64_MAX)return false;
        n->pll_hz=0;n->pll_due=UINT64_MAX;n->sr&=~LOCK;
        if(div && mul){
            if(n->main_hz%div)return false;
            const uint64_t input=n->main_hz/div;
            if(input<1000000 || input>40000000)return false; /* Rev C Table 45-24. */
            n->pll_hz=input*(mul+1);
            /* Deliberately finite, includes the Due 12 -> 168 -> 84 MHz path. */
            if(n->pll_hz<80000000 || n->pll_hz>240000000)return false;
            n->pll_due=due(n->now,((v>>8)&63)*8);
        }
        n->pllar=v;return true;
    }
    case 0x30:{
        if(v&~0x1073 || n->mck_due!=UINT64_MAX || n->select_due!=UINT64_MAX)return false;
        n->mckr=v;uint64_t hz;if(!rate(n,&hz))return false;
        n->sr&=~MCK;n->mck_due=due(n->now,1);return true;
    }
    case 0x60:case 0x64:
        if(v&~(IRQ_MASK|(n->usb_profile?LOCKU:0)))return false;
        if(o==0x60)n->imr|=v;else n->imr&=~v;return true;
    case 0xe4:
        if((v>>8)==0x504d43){n->wp=(v&1)!=0;n->wpsr=0;}return true;
    case 0x38:
        if(!n->usb_profile || (v&~UINT32_C(0xf01)))return false;
        n->usb=v;return true;
    case 0x100:case 0x104:
        if(!n->usb_profile)return v==0;
        if(v&~(UOTGHS_GATE|(n->adc_profile?UINT32_C(0x20):0)))return false;
        if(o==0x100)n->pcsr1|=v;else n->pcsr1&=~v;return true;
    default:return false;
    }
}
bool lq_sam_pmc_write(LqSamPmc *s,uint32_t o,unsigned size,uint32_t value,uint64_t now){
    if(!s || size!=4 || (o&3))return false;
    LqSamPmc n=*s;
    if(!lq_sam_pmc_advance(&n,now) || !write(&n,o,value))return false;
    *s=n;return true;
}
bool lq_sam_pmc_irq(const LqSamPmc *s){return (s->sr&s->imr)!=0;}
