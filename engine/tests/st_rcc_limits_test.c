/* Descriptor-supplied RCC limits: independent PLL/divider enumeration.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_rcc_clock.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){++failures;if(failures<8)fprintf(stderr,"line %d: %s\n",__LINE__,#x);}}while(0)
static const LqStRccClockConfig f401={16000000,8000000,500,1000,2000,84000000,84000000,42000000,84000000,192,0x9f,0};
static bool plan(LqStRccClock *r,uint32_t reg,uint32_t value){
    const LqStRccClock before=*r;LqStRccClock next;LqStRccEffects e;
    memset(&next,0xa5,sizeof(next));const LqStRccClock unmodified=next;
    memset(&e,0x5a,sizeof(e));const LqStRccEffects old=e;
    const bool ok=lq_st_rcc_clock_write(r,reg,value,0,&next,&e);
    CHECK(!memcmp(r,&before,sizeof(before)));
    if(ok)*r=next;else{CHECK(!memcmp(&next,&unmodified,sizeof(next)));CHECK(!memcmp(&e,&old,sizeof(e)));}
    return ok;
}
int main(void){
    LqStRccClock r;uint32_t value;CHECK(lq_st_rcc_clock_init(&r,f401));
    CHECK(lq_st_rcc_clock_read(&r,0x30,&value) && value==0);
    CHECK(plan(&r,0x30,0x9f) && r.gates.ahb1enr==0x9f);
    CHECK(plan(&r,0x30,0) && !r.gates.ahb1enr);
    CHECK(!plan(&r,0x30,1u<<20) && !plan(&r,0x30,1u<<5) && !plan(&r,0x10,1u<<8));
    CHECK(plan(&r,0x10,0x9f) && r.gates.ahb1rstr==0x9f);
    CHECK(lq_st_rcc_clock_init_devices(&r,f401,0,3u<<21));
    CHECK(plan(&r,0x30,0x600001) && plan(&r,0x10,0x600001));
    for(unsigned m=2;m<=63;++m)for(unsigned n=50;n<=432;++n)for(unsigned p=0;p<4;++p){
        CHECK(lq_st_rcc_clock_init(&r,f401));
        const uint32_t cfg=m|(n<<6)|(p<<16)|(1u<<22)|(7u<<24);
        CHECK(plan(&r,4,cfg));
        const uint64_t vco=8000000ULL*n;
        const bool valid=n>=192 && 8000000ULL>=1000000ULL*m && 8000000ULL<=2000000ULL*m &&
            vco>=192000000ULL*m && vco<=432000000ULL*m && vco<=84000000ULL*m*2*(p+1);
        CHECK(plan(&r,0,0x01010083)==valid);
    }
    static const unsigned ahb[]={1,1,1,1,1,1,1,1,2,4,8,16,64,128,256,512};
    static const unsigned apb[]={1,1,1,1,2,4,8,16};
    for(unsigned a=0;a<16;++a)for(unsigned b=0;b<8;++b)for(unsigned c=0;c<8;++c){
        CHECK(lq_st_rcc_clock_init(&r,f401));r.pllcfgr=0x07415408;r.cr|=0x03030000;
        r.cfgr=10u|(a<<4)|(b<<10)|(c<<13);LqStRccRates rates;
        const bool valid=84000000ULL<=42000000ULL*ahb[a]*apb[b];
        CHECK(lq_st_rcc_clock_rates(&r,&rates)==valid);
        if(valid){CHECK(rates.sysclk.num==84000000 && rates.sysclk.den==1);
            CHECK(rates.hclk.num*ahb[a]==84000000ULL*rates.hclk.den);
            CHECK(rates.pclk1.num*ahb[a]*apb[b]==84000000ULL*rates.pclk1.den);
            CHECK(rates.pclk2.num*ahb[a]*apb[c]==84000000ULL*rates.pclk2.den);
            CHECK(rates.apb1_timer.num*ahb[a]*apb[b]==84000000ULL*rates.apb1_timer.den*(apb[b]==1?1:2));}
    }
    for(unsigned i=0;i<9;++i){LqStRccClockConfig bad=f401;
        switch(i){case 0:bad.sysclk_max_hz=0;break;case 1:bad.hclk_max_hz=168000000;break;
        case 2:bad.pclk1_max_hz=42000001;break;case 3:bad.pclk2_max_hz=84000001;break;
        case 4:bad.pll_n_min=49;break;case 5:bad.pll_n_min=433;break;
        case 6:bad.gpio_mask=0;break;case 7:bad.gpio_mask=0x200;break;default:bad.ahb1_fixed_bits=1;break;}
        memset(&r,0xa5,sizeof(r));const LqStRccClock before=r;
        CHECK(!lq_st_rcc_clock_init(&r,bad) && !memcmp(&r,&before,sizeof(r)));
    }
    const LqStRccClockConfig f411={16000000,25000000,500,1000,2000,100000000,100000000,50000000,100000000,50,0x87,0,LQ_ST_RCC_PROFILE_F411};
    for(unsigned m=2;m<=63;++m)for(unsigned n=50;n<=432;++n)for(unsigned p=0;p<4;++p){
        CHECK(lq_st_rcc_clock_init(&r,f411));
        CHECK(plan(&r,4,m|(n<<6)|(p<<16)|(1u<<22)|(4u<<24)));
        const uint64_t vco=25000000ULL*n;
        const bool valid=25000000ULL>=1000000ULL*m && 25000000ULL<=2000000ULL*m &&
            vco>=100000000ULL*m && vco<=432000000ULL*m && vco<=100000000ULL*m*2*(p+1);
        CHECK(plan(&r,0,0x01010083)==valid);
    }
    for(unsigned a=0;a<16;++a)for(unsigned b=0;b<8;++b)for(unsigned c=0;c<8;++c){
        CHECK(lq_st_rcc_clock_init(&r,f411));r.pllcfgr=25u|(200u<<6)|(1u<<22)|(4u<<24);r.cr|=0x03030000;
        r.cfgr=10u|(a<<4)|(b<<10)|(c<<13);LqStRccRates rates;
        const bool valid=100000000ULL<=50000000ULL*ahb[a]*apb[b];
        CHECK(lq_st_rcc_clock_rates(&r,&rates)==valid);
        if(valid){CHECK(rates.sysclk.num==100000000 && rates.sysclk.den==1);
            CHECK(rates.pclk1.num*ahb[a]*apb[b]==100000000ULL*rates.pclk1.den);
            CHECK(rates.pclk2.num*ahb[a]*apb[c]==100000000ULL*rates.pclk2.den);}
    }
    for(unsigned i=0;i<6;++i){LqStRccClockConfig bad=f411;
        switch(i){case 0:bad.profile=2;break;case 1:bad.sysclk_max_hz=100000001;break;case 2:bad.pclk1_max_hz=50000001;break;
            case 3:bad.pclk2_max_hz=100000001;break;case 4:bad.ahb1_fixed_bits=1u<<20;break;default:bad.profile=0;break;}
        memset(&r,0xa5,sizeof(r));const LqStRccClock before=r;CHECK(!lq_st_rcc_clock_init(&r,bad) && !memcmp(&r,&before,sizeof(r)));
    }
    printf("RCC limits: checks=%u failures=%u PLL=enumerated APB=matrix gates=descriptor refusal=atomic F411=100MHz\n",checks,failures);
    return failures?1:0;
}
