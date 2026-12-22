/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_rcc_clock.h"
#include <string.h>
#define HSI_ON 1u
#define HSI_RDY 2u
#define HSE_ON (1u<<16)
#define HSE_RDY (1u<<17)
#define HSE_BYP (1u<<18)
#define PLL_ON (1u<<24)
#define PLL_RDY (1u<<25)
#define PLL_SRC (1u<<22)
#define PLL_MASK 0x0f437fffu
static uint64_t gcd(uint64_t a,uint64_t b){while(b){const uint64_t r=a%b;a=b;b=r;}return a;}
static LqStRccRate rate(uint64_t num,uint64_t den){const uint64_t g=gcd(num,den);const LqStRccRate r={num/g,den/g};return r;}
static LqStRccRate divide(LqStRccRate r,unsigned d){return rate(r.num,r.den*d);}
static bool maximum(LqStRccRate r,uint64_t max){return r.den && r.num<=max*r.den;}
static unsigned source(const LqStRccClock *r){return (r->cfgr>>2)&3;}
static bool ready(const LqStRccClock *r,unsigned s){return s==0?(r->cr&HSI_RDY)!=0:s==1?(r->cr&HSE_RDY)!=0:s==2?(r->cr&PLL_RDY)!=0:false;}
static bool pll(const LqStRccClock *r,LqStRccRate *output,LqStRccRate *usb){
    const uint32_t m=r->pllcfgr&63,n=(r->pllcfgr>>6)&511,p=2*(((r->pllcfgr>>16)&3)+1),q=(r->pllcfgr>>24)&15;
    const uint64_t input=(r->pllcfgr&PLL_SRC)?r->config.hse_hz:r->config.hsi_hz;
    if(m<2 || n<r->config.pll_n_min || n>432 || q<2 || input<1000000ULL*m || input>2000000ULL*m)return false;
    const uint64_t vco=input*n;
    if(vco<(r->config.profile==LQ_ST_RCC_PROFILE_F411?100000000ULL:192000000ULL)*m || vco>432000000ULL*m)return false;
    *output=rate(vco,(uint64_t)m*p);*usb=rate(vco,(uint64_t)m*q);return maximum(*output,r->config.sysclk_max_hz);
}
bool lq_st_rcc_clock_rates(const LqStRccClock *r,LqStRccRates *out){
    if(!r || !out)return false;
    LqStRccRates rates={0};const unsigned s=source(r);
    if(s==0)rates.sysclk=rate(r->config.hsi_hz,1);else if(s==1)rates.sysclk=rate(r->config.hse_hz,1);
    else if(s==2){if(!pll(r,&rates.sysclk,&rates.pll48))return false;}else return false;
    if((r->cr&PLL_RDY) && s!=2){LqStRccRate unused;if(!pll(r,&unused,&rates.pll48))return false;}
    static const unsigned ahb[]={1,1,1,1,1,1,1,1,2,4,8,16,64,128,256,512};
    static const unsigned apb[]={1,1,1,1,2,4,8,16};
    const unsigned a=ahb[(r->cfgr>>4)&15],b1=apb[(r->cfgr>>10)&7],b2=apb[(r->cfgr>>13)&7];
    rates.hclk=divide(rates.sysclk,a);rates.pclk1=divide(rates.hclk,b1);rates.pclk2=divide(rates.hclk,b2);
    rates.apb1_timer=b1==1?rates.pclk1:rate(rates.pclk1.num*2,rates.pclk1.den);
    rates.apb2_timer=b2==1?rates.pclk2:rate(rates.pclk2.num*2,rates.pclk2.den);
    if(!maximum(rates.sysclk,r->config.sysclk_max_hz) || !maximum(rates.hclk,r->config.hclk_max_hz) || !maximum(rates.pclk1,r->config.pclk1_max_hz) || !maximum(rates.pclk2,r->config.pclk2_max_hz))return false;
    *out=rates;return true;
}
bool lq_st_rcc_clock_init(LqStRccClock *r,LqStRccClockConfig c){
    if(!r || c.hsi_hz!=16000000 || c.hse_hz<4000000 || c.hse_hz>26000000 || !c.hsi_start_ns || !c.hse_start_ns || !c.pll_lock_ns)return false;
    if(c.profile>LQ_ST_RCC_PROFILE_F411)return false;
    const bool f411=c.profile==LQ_ST_RCC_PROFILE_F411;
    const bool custom=c.sysclk_max_hz || c.hclk_max_hz || c.pclk1_max_hz || c.pclk2_max_hz || c.pll_n_min || c.gpio_mask || c.ahb1_fixed_bits || c.profile;
    if(!custom){c.sysclk_max_hz=c.hclk_max_hz=168000000;c.pclk1_max_hz=42000000;c.pclk2_max_hz=84000000;c.pll_n_min=50;c.gpio_mask=0x1ff;c.ahb1_fixed_bits=1u<<20;}
    if(c.sysclk_max_hz<16000000 || c.sysclk_max_hz>(f411?100000000u:168000000u) || c.hclk_max_hz<16000000 || c.hclk_max_hz>c.sysclk_max_hz ||
       c.pclk1_max_hz<16000000 || c.pclk1_max_hz>(f411?50000000u:42000000u) || c.pclk1_max_hz>c.pclk2_max_hz || c.pclk2_max_hz>(f411?100000000u:84000000u) || c.pclk2_max_hz>c.hclk_max_hz ||
       (f411 && c.ahb1_fixed_bits) ||
       c.pll_n_min<50 || c.pll_n_min>432 || !c.gpio_mask || (c.gpio_mask&~0x1ffu) || (c.ahb1_fixed_bits&~(1u<<20)))return false;
    LqStRccClock value={0};value.config=c;value.cr=0x83;value.pllcfgr=0x24003010;
    value.hsi_due=value.hse_due=value.pll_due=UINT64_MAX;if(!lq_st_rcc_init(&value.gates,c.hsi_hz))return false;value.gates.ahb1enr=c.ahb1_fixed_bits;*r=value;return true;
}
bool lq_st_rcc_clock_init_apb1(LqStRccClock *r,LqStRccClockConfig c,uint32_t mask){
    if(!r || (mask&~15u))return false;
    return lq_st_rcc_clock_init_apb1_devices(r,c,mask);
}
bool lq_st_rcc_clock_init_apb1_devices(LqStRccClock *r,LqStRccClockConfig c,uint32_t mask){
    return lq_st_rcc_clock_init_devices(r,c,mask,0);
}
bool lq_st_rcc_clock_init_devices(LqStRccClock *r,LqStRccClockConfig c,uint32_t mask,uint32_t ahb){
    if(!r || (mask&~0x1006000fu) || (ahb&~0x600000u))return false;
    LqStRccClock next;if(!lq_st_rcc_clock_init(&next,c))return false;
    next.apb1_supported=mask;next.ahb1_supported=ahb;*r=next;return true;
}
static bool due(uint64_t now,uint32_t delay,uint64_t *out){if(now>=UINT64_MAX-delay)return false;*out=now+delay;return true;}
static bool advance(LqStRccClock *r,uint64_t now){
    if(now<r->now)return false;
    /* If the consumer jumps over two deadlines, PLL lock starts at the input
     * readiness instant, not at the later observation. UINT64_MAX is a sentinel. */
    uint64_t input_ready=r->now;
    if(!ready(r,(r->pllcfgr&PLL_SRC)?1:0))
        input_ready=(r->pllcfgr&PLL_SRC)?r->hse_due:r->hsi_due;
    r->now=now;
    if(r->hsi_due!=UINT64_MAX && r->hsi_due<=now){r->cr|=HSI_RDY;r->cir|=4;r->hsi_due=UINT64_MAX;}
    if(r->hse_due!=UINT64_MAX && r->hse_due<=now){r->cr|=HSE_RDY;r->cir|=8;r->hse_due=UINT64_MAX;}
    if((r->cr&PLL_ON) && !(r->cr&PLL_RDY) && r->pll_due==UINT64_MAX && ready(r,(r->pllcfgr&PLL_SRC)?1:0)){
        if(!due(input_ready,r->config.pll_lock_ns,&r->pll_due))return false;
    }
    if(r->pll_due!=UINT64_MAX && r->pll_due<=now){r->cr|=PLL_RDY;r->cir|=16;r->pll_due=UINT64_MAX;}
    return true;
}
bool lq_st_rcc_clock_advance(LqStRccClock *r,uint64_t now){if(!r)return false;LqStRccClock next=*r;if(!advance(&next,now))return false;*r=next;return true;}
uint64_t lq_st_rcc_clock_next(const LqStRccClock *r){if(!r)return UINT64_MAX;uint64_t n=r->hsi_due;if(r->hse_due<n)n=r->hse_due;if(r->pll_due<n)n=r->pll_due;return n;}
bool lq_st_rcc_clock_pending(const LqStRccClock *r){return r && (r->cfgr&3)!=source(r) && ready(r,r->cfgr&3);}
bool lq_st_rcc_clock_switch(const LqStRccClock *r,LqStRccClock *out){
    if(!r || !out)return false;
    LqStRccClock next=*r;LqStRccRates rates;
    if(lq_st_rcc_clock_pending(r))next.cfgr=(next.cfgr&~12u)|((next.cfgr&3)<<2);
    if(!lq_st_rcc_clock_rates(&next,&rates))return false;
    *out=next;return true;
}
bool lq_st_rcc_clock_irq(const LqStRccClock *r){return r && (r->cir & (r->cir>>8) & 0x1c)!=0;}
bool lq_st_rcc_clock_read(const LqStRccClock *r,uint32_t at,uint32_t *v){
    if(!r || !v)return false;
    switch(at){case 0:*v=r->cr;return true;case 4:*v=r->pllcfgr;return true;case 8:*v=r->cfgr;return true;case 12:*v=r->cir;return true;
    case 0x20:if(!r->apb1_supported)return false;*v=r->apb1rstr;return true;
    case 0x40:if(!r->apb1_supported)return false;*v=r->apb1enr;return true;
    default:return lq_st_rcc_read(&r->gates,at,v);}
}
bool lq_st_rcc_clock_write(const LqStRccClock *r,uint32_t at,uint32_t v,uint64_t now,LqStRccClock *out,LqStRccEffects *effects){
    if(!r || !out || !effects || now<r->now)return false;
    LqStRccClock next=*r;LqStRccEffects e={0};next.now=now;
    switch(at){
    case 0:{
        const uint32_t writable=HSI_ON|0xf8u|HSE_ON|HSE_BYP|PLL_ON,ro=HSI_RDY|HSE_RDY|PLL_RDY|0xff00u;
        if(v&~(writable|ro))return false;
        const uint32_t proposed=(next.cr&~writable)|(v&writable);
        if(!(proposed&HSI_ON) && (source(r)==0 || ((proposed&PLL_ON) && !(next.pllcfgr&PLL_SRC))))return false;
        if(!(proposed&HSE_ON) && (source(r)==1 || ((proposed&PLL_ON) && (next.pllcfgr&PLL_SRC))))return false;
        if(!(proposed&PLL_ON) && source(r)==2)return false;
        if(((proposed^r->cr)&HSE_BYP) && (r->cr&HSE_ON))return false;
        next.cr=proposed;
        if(!(proposed&HSI_ON)){next.cr&=~HSI_RDY;next.hsi_due=UINT64_MAX;}
        else if(!(r->cr&HSI_ON) && !due(now,next.config.hsi_start_ns,&next.hsi_due))return false;
        if(!(proposed&HSE_ON)){next.cr&=~HSE_RDY;next.hse_due=UINT64_MAX;}
        else if(!(r->cr&HSE_ON) && !due(now,next.config.hse_start_ns,&next.hse_due))return false;
        if(!(proposed&PLL_ON)){next.cr&=~PLL_RDY;next.pll_due=UINT64_MAX;}
        else if(!(r->cr&PLL_ON)){
            LqStRccRate p,q;if(!pll(&next,&p,&q))return false;
            if(ready(&next,(next.pllcfgr&PLL_SRC)?1:0) && !due(now,next.config.pll_lock_ns,&next.pll_due))return false;
        }break;
    }
    case 4:if(!(r->cr&PLL_ON))next.pllcfgr=(r->pllcfgr&~PLL_MASK)|(v&PLL_MASK);break;
    case 8:if((v&~0xfcffu) || (v&3)==3)return false;next.cfgr=(r->cfgr&12u)|(v&0xfcf3u);break;
    case 12:if(v&~0x001c1c1cu)return false;next.cir=(r->cir&~0x1c00u)|(v&0x1c00u);next.cir&=~((v>>16)&0x1c);break;
    case 0x20:case 0x40:
        if(!r->apb1_supported || (v&~r->apb1_supported))return false;
        if(at==0x20)next.apb1rstr=v;else next.apb1enr=v;break;
    case 0x10:case 0x30:
        if(at==0x10){
            if(v&~(r->config.gpio_mask|r->ahb1_supported))return false;
            e.gpio_reset=(uint16_t)(v&~r->gates.ahb1rstr&r->config.gpio_mask);next.gates.ahb1rstr=v;
        }else {
            if((v&r->config.ahb1_fixed_bits)!=r->config.ahb1_fixed_bits || (v&~(r->config.ahb1_fixed_bits|r->config.gpio_mask|r->ahb1_supported)))return false;
            next.gates.ahb1enr=v;
        }break;
    default:if(!lq_st_rcc_write(&next.gates,at,v,&e))return false;break;
    }
    if(!lq_st_rcc_clock_switch(&next,&next))return false;
    *out=next;*effects=e;return true;
}
