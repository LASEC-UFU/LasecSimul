/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_rcc_clock.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
static const LqStRccClockConfig config={16000000,8000000,500,1000,2000,0,0,0,0,0,0,0};
static const uint32_t pll168=8u|(336u<<6)|(1u<<22)|(7u<<24);
static void write32(LqStRccClock *r,uint32_t at,uint32_t v,uint64_t now){
    LqStRccClock next;LqStRccEffects effects;
    const LqStRccClock before=*r;
    const bool ok=lq_st_rcc_clock_write(r,at,v,now,&next,&effects);
    CHECK(ok);CHECK(memcmp(r,&before,sizeof(*r))==0);
    if(ok)*r=next;
}
static void refused(LqStRccClock *r,uint32_t at,uint32_t v,uint64_t now){
    const LqStRccClock before=*r;LqStRccClock next,untouched;
    memset(&next,0xa5,sizeof(next));untouched=next;
    LqStRccEffects effects;memset(&effects,0x5a,sizeof(effects));
    const LqStRccEffects old=effects;
    CHECK(!lq_st_rcc_clock_write(r,at,v,now,&next,&effects));
    CHECK(memcmp(r,&before,sizeof(*r))==0);
    CHECK(memcmp(&next,&untouched,sizeof(next))==0);
    CHECK(memcmp(&effects,&old,sizeof(old))==0);
}
static void hz(LqStRccRate r,uint64_t n,uint64_t d){CHECK(r.num==n && r.den==d);}
static void ready_pll(LqStRccClock *r){
    CHECK(lq_st_rcc_clock_init(r,config));
    write32(r,4,pll168,0);write32(r,0,0x01010083,0);
    CHECK(lq_st_rcc_clock_next(r)==1000);
    CHECK(lq_st_rcc_clock_advance(r,1000));CHECK(lq_st_rcc_clock_next(r)==3000);
    CHECK(lq_st_rcc_clock_advance(r,3000));CHECK((r->cr&0x02020000)==0x02020000);
}
int main(void){
    LqStRccClock r,next;LqStRccRates rates;uint32_t v;
    CHECK(lq_st_rcc_clock_init(&r,config));CHECK(lq_st_rcc_clock_rates(&r,&rates));
    hz(rates.hclk,16000000,1);hz(rates.apb1_timer,16000000,1);
    CHECK(!rates.pll48.num && !rates.pll48.den);
    CHECK(lq_st_rcc_clock_read(&r,0,&v) && v==0x83);
    CHECK(lq_st_rcc_clock_read(&r,4,&v) && v==0x24003010);
    CHECK(lq_st_rcc_clock_next(&r)==UINT64_MAX && !lq_st_rcc_clock_irq(&r));
    CHECK(lq_st_rcc_clock_advance(&r,UINT64_MAX));CHECK(r.cr==0x83 && !r.cir);
    CHECK(lq_st_rcc_clock_init(&r,config));
    refused(&r,0,0,0);refused(&r,0,0x80083,0);refused(&r,8,3,0);
    refused(&r,8,1u<<24,0);refused(&r,12,1,0);refused(&r,1,0,0);
    refused(&r,0x30,0,0);refused(&r,0,0x10083,UINT64_MAX-999);
    LqStRccClockConfig bad=config;bad.hse_hz=3999999;
    const LqStRccClock initial=r;
    CHECK(!lq_st_rcc_clock_init(&r,bad));CHECK(memcmp(&initial,&r,sizeof(r))==0);

    /* A requested source does not become SWS until ready and explicitly committed. */
    write32(&r,0,0x10083,0);write32(&r,8,1,0);
    CHECK((r.cfgr&15)==1 && !lq_st_rcc_clock_pending(&r));
    CHECK(lq_st_rcc_clock_advance(&r,999));CHECK(!(r.cr&(1u<<17)));
    CHECK(lq_st_rcc_clock_advance(&r,1000));CHECK(lq_st_rcc_clock_pending(&r));
    CHECK((r.cfgr&15)==1);CHECK(lq_st_rcc_clock_switch(&r,&next));
    CHECK((r.cfgr&15)==1 && (next.cfgr&15)==5);r=next;
    CHECK(lq_st_rcc_clock_rates(&r,&rates));hz(rates.sysclk,8000000,1);
    refused(&r,0,0x83,1000);refused(&r,0,0x50083,1000);
    CHECK(!lq_st_rcc_clock_irq(&r));write32(&r,12,0x800,1000);
    CHECK(lq_st_rcc_clock_irq(&r));write32(&r,12,0x80800,1000);
    CHECK(!lq_st_rcc_clock_irq(&r) && !(r.cir&8));
    write32(&r,8,0,1000);write32(&r,0,0x83,1000);
    CHECK(!(r.cr&0x20000) && lq_st_rcc_clock_next(&r)==UINT64_MAX);
    /* Disable before readiness cancels both deadline and ready flag. */
    write32(&r,0,0x10083,1000);write32(&r,0,0x83,1001);
    CHECK(lq_st_rcc_clock_advance(&r,3000));CHECK(!(r.cr&0x20000) && !(r.cir&8));
    refused(&r,8,0,2999);

    ready_pll(&r);CHECK(lq_st_rcc_clock_rates(&r,&rates));hz(rates.pll48,48000000,1);
    /* APB prescalers must precede selecting 168 MHz. Refusal is atomic. */
    refused(&r,8,2,3000);write32(&r,8,(5u<<10)|(4u<<13)|2,3000);
    CHECK((r.cfgr&15)==10);CHECK(lq_st_rcc_clock_rates(&r,&rates));
    hz(rates.sysclk,168000000,1);hz(rates.pclk1,42000000,1);hz(rates.pclk2,84000000,1);
    hz(rates.apb1_timer,84000000,1);hz(rates.apb2_timer,168000000,1);
    refused(&r,0,0x10083,3000);refused(&r,0,0x01000083,3000);
    const uint32_t original=r.pllcfgr;write32(&r,4,0,3000);CHECK(r.pllcfgr==original);
    static const unsigned ahb[]={1,1,1,1,1,1,1,1,2,4,8,16,64,128,256,512};
    static const unsigned apb[]={1,1,1,1,2,4,8,16};
    for(unsigned a=0;a<16;++a)for(unsigned b=0;b<8;++b)for(unsigned c=0;c<8;++c){
        const uint32_t value=2|(a<<4)|(b<<10)|(c<<13);
        const bool valid=168000000ULL<=42000000ULL*ahb[a]*apb[b] &&
                         168000000ULL<=84000000ULL*ahb[a]*apb[c];
        LqStRccEffects effects;CHECK(lq_st_rcc_clock_write(&r,8,value,3000,&next,&effects)==valid);
        if(valid){CHECK(lq_st_rcc_clock_rates(&next,&rates));
            CHECK(rates.hclk.num*ahb[a]==168000000ULL*rates.hclk.den);
            CHECK(rates.pclk1.num*ahb[a]*apb[b]==168000000ULL*rates.pclk1.den);
            CHECK(rates.pclk2.num*ahb[a]*apb[c]==168000000ULL*rates.pclk2.den);
            CHECK(rates.apb1_timer.num*ahb[a]*apb[b]==168000000ULL*rates.apb1_timer.den*(apb[b]==1?1:2));
        }
    }
    /* A late observation must process HSE then PLL at their original instants. */
    CHECK(lq_st_rcc_clock_init(&r,config));write32(&r,4,pll168,0);
    write32(&r,0,0x01010083,0);CHECK(lq_st_rcc_clock_advance(&r,10000));
    CHECK((r.cr&0x02020000)==0x02020000 && lq_st_rcc_clock_next(&r)==UINT64_MAX);
    write32(&r,12,0x1c00,10000);CHECK(lq_st_rcc_clock_irq(&r));
    write32(&r,12,0x181c00,10000);CHECK(!lq_st_rcc_clock_irq(&r));
    /* Reset effects remain a plan, so a failed CPU rebase cannot reset GPIO. */
    LqStRccEffects effects;CHECK(lq_st_rcc_clock_write(&r,0x30,0x100001,10000,&next,&effects));
    CHECK(!lq_st_rcc_gpio_access(&r.gates,0) && lq_st_rcc_gpio_access(&next.gates,0));r=next;
    CHECK(lq_st_rcc_clock_write(&r,0x10,1,10000,&next,&effects));
    CHECK(effects.gpio_reset==1 && !r.gates.ahb1rstr && next.gates.ahb1rstr==1);
    /* Nonintegral physical rates remain exact, never rounded to integer Hz. */
    CHECK(lq_st_rcc_clock_init(&r,config));write32(&r,8,1|(15u<<4),0);
    write32(&r,0,0x10083,0);CHECK(lq_st_rcc_clock_advance(&r,1000));
    CHECK(lq_st_rcc_clock_switch(&r,&next));CHECK(lq_st_rcc_clock_rates(&next,&rates));
    hz(rates.hclk,15625,1); /* 8 MHz / 512 */
    bad=config;bad.hse_hz=8000001;CHECK(lq_st_rcc_clock_init(&r,bad));
    write32(&r,8,1|(15u<<4),0);write32(&r,0,0x10083,0);
    CHECK(lq_st_rcc_clock_advance(&r,1000));CHECK(lq_st_rcc_clock_switch(&r,&next));
    CHECK(lq_st_rcc_clock_rates(&next,&rates));hz(rates.hclk,8000001,512);
    /* Parameter-domain errors are detected when PLL is enabled, without
     * publishing ON/deadlines/effects. Programming an OFF PLL remains allowed. */
    const uint32_t invalid_pll[]={
        1u|(336u<<6)|(1u<<22)|(7u<<24),
        8u|(49u<<6)|(1u<<22)|(7u<<24),
        8u|(433u<<6)|(1u<<22)|(7u<<24),
        8u|(336u<<6)|(1u<<22)|(1u<<24),
        63u|(336u<<6)|(1u<<22)|(7u<<24),
        2u|(100u<<6)|(1u<<22)|(7u<<24),
        8u|(100u<<6)|(1u<<22)|(7u<<24),
        8u|(400u<<6)|(1u<<22)|(7u<<24)};
    for(unsigned i=0;i<sizeof(invalid_pll)/sizeof(*invalid_pll);++i){
        CHECK(lq_st_rcc_clock_init(&r,config));write32(&r,4,invalid_pll[i],0);
        refused(&r,0,0x01010083,0);
    }
    /* HSI can restart while HSE supplies SYSCLK; PLL lock cancellation is final. */
    CHECK(lq_st_rcc_clock_init(&r,config));write32(&r,0,0x10083,0);
    CHECK(lq_st_rcc_clock_advance(&r,1000));write32(&r,8,1,1000);
    write32(&r,0,0x10082,1000);CHECK(!(r.cr&3));
    write32(&r,0,0x10083,1000);CHECK(!(r.cr&2) && lq_st_rcc_clock_next(&r)==1500);
    CHECK(lq_st_rcc_clock_advance(&r,1499));CHECK(!(r.cr&2));
    CHECK(lq_st_rcc_clock_advance(&r,1500));CHECK((r.cr&2) && (r.cir&4));
    write32(&r,4,pll168,1500);write32(&r,0,0x01010083,1500);
    CHECK(lq_st_rcc_clock_next(&r)==3500);write32(&r,0,0x10083,1501);
    CHECK(lq_st_rcc_clock_advance(&r,5000));CHECK(!(r.cr&0x03000000) && !(r.cir&16));
    /* An impossible lock deadline rolls back the entire readiness transition. */
    CHECK(lq_st_rcc_clock_init(&r,config));write32(&r,4,pll168,0);
    write32(&r,0,0x01010083,UINT64_MAX-2000);
    const LqStRccClock overflow=r;
    CHECK(!lq_st_rcc_clock_advance(&r,UINT64_MAX-1000));
    CHECK(memcmp(&r,&overflow,sizeof(r))==0);
    CHECK(!lq_st_rcc_clock_init(NULL,config) && !lq_st_rcc_clock_rates(NULL,&rates));
    CHECK(!lq_st_rcc_clock_read(&r,0,NULL) && !lq_st_rcc_clock_switch(&r,NULL));
    CHECK(lq_st_rcc_clock_init_apb1(&r,config,3));
    write32(&r,0x40,3,0);CHECK(r.apb1enr==3 && lq_st_rcc_clock_read(&r,0x40,&v) && v==3);
    write32(&r,0x20,2,0);CHECK(r.apb1rstr==2 && lq_st_rcc_clock_read(&r,0x20,&v) && v==2);
    refused(&r,0x40,4,0);refused(&r,0x20,4,0);
    const LqStRccClock old_apb=r;CHECK(!lq_st_rcc_clock_init_apb1(&r,config,16) && !memcmp(&r,&old_apb,sizeof(r)));
    /* DMA gate/reset selection is explicit; old profiles still refuse it. */
    CHECK(lq_st_rcc_clock_init_devices(&r,config,0x6000f,1u<<22));
    write32(&r,0x30,0x00500001,0);CHECK(r.gates.ahb1enr==0x00500001);
    write32(&r,0x10,0x00400001,0);CHECK(r.gates.ahb1rstr==0x00400001);
    refused(&r,0x30,0x00700001,0);refused(&r,0x10,0x00600001,0);
    const LqStRccClock dma_rcc=r;CHECK(!lq_st_rcc_clock_init_devices(&r,config,0,1u<<23) && !memcmp(&r,&dma_rcc,sizeof(r)));
    CHECK(lq_st_rcc_clock_init_apb1_devices(&r,config,0x6000f));refused(&r,0x30,0x00500001,0);refused(&r,0x10,1u<<22,0);
    printf("STM32 RCC clock IP: checks=%u failures=%u divider_combinations=1024 plans=atomic readiness=ordered rational=exact\n",checks,failures);
    return failures!=0;
}
