/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_rcc.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
static void write32(LqStRcc *r,uint32_t at,uint32_t v,LqStRccEffects *e){CHECK(lq_st_rcc_write(r,at,v,e));}
int main(void){
    LqStRcc r;LqStRccEffects e;uint32_t v=0;CHECK(lq_st_rcc_init(&r,16000000));
    CHECK(lq_st_rcc_read(&r,0,&v) && v==0x83);CHECK(lq_st_rcc_read(&r,4,&v) && v==0x24003010);
    CHECK(lq_st_rcc_read(&r,0x30,&v) && v==0x100000);CHECK(!lq_st_rcc_syscfg_access(&r));
    for(unsigned port=0;port<9;++port){
        CHECK(lq_st_rcc_init(&r,16000000));const uint32_t bit=1u<<port;
        CHECK(!lq_st_rcc_gpio_access(&r,port));write32(&r,0x30,0x100000|bit,&e);
        CHECK(lq_st_rcc_gpio_access(&r,port) && !e.gpio_reset && !e.syscfg_reset);
        for(unsigned other=0;other<9;++other)CHECK(lq_st_rcc_gpio_access(&r,other)==(other==port));
        write32(&r,0x10,bit,&e);CHECK(e.gpio_reset==bit && !lq_st_rcc_gpio_access(&r,port));
        write32(&r,0x10,bit,&e);CHECK(!e.gpio_reset);write32(&r,0x10,0,&e);CHECK(lq_st_rcc_gpio_access(&r,port));
        write32(&r,0x30,0x100000,&e);CHECK(!lq_st_rcc_gpio_access(&r,port));
        write32(&r,0x10,bit,&e);CHECK(e.gpio_reset==bit); /* Reset is independent of gate. */
    }
    write32(&r,0x44,0x4000,&e);CHECK(lq_st_rcc_syscfg_access(&r));write32(&r,0x24,0x4000,&e);
    CHECK(e.syscfg_reset && !lq_st_rcc_syscfg_access(&r));write32(&r,0x24,0x4000,&e);CHECK(!e.syscfg_reset);
    write32(&r,0x24,0,&e);CHECK(lq_st_rcc_syscfg_access(&r));write32(&r,0x44,0,&e);CHECK(!lq_st_rcc_syscfg_access(&r));
    const uint32_t invalid[][2]={{0,0x01000083},{0,0x10083},{0,0},{4,0},{8,0x80},{12,1},{0x10,0x200},{0x24,1},{0x30,1},{0x30,0x300000},{0x44,1},{0x50,0},{1,0}};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);++i){
        const LqStRcc before=r;e.gpio_reset=0x5a5a;e.syscfg_reset=true;
        CHECK(!lq_st_rcc_write(&r,invalid[i][0],invalid[i][1],&e));CHECK(memcmp(&r,&before,sizeof(r))==0 && e.gpio_reset==0x5a5a && e.syscfg_reset);
    }
    const LqStRcc before=r;CHECK(!lq_st_rcc_init(&r,168000000) && memcmp(&r,&before,sizeof(r))==0);
    CHECK(!lq_st_rcc_gpio_access(&r,9) && !lq_st_rcc_gpio_access(NULL,0));
    CHECK(!lq_st_rcc_read(&r,1,&v) && !lq_st_rcc_write(&r,0,0x83,NULL));
    CHECK(lq_st_rcc_init_devices(&r,16000000,0x87,0));
    CHECK(lq_st_rcc_read(&r,0x30,&v) && v==0);
    CHECK(lq_st_rcc_write_devices(&r,0x30,5,&e,0x87,0));
    CHECK(lq_st_rcc_gpio_access(&r,0) && lq_st_rcc_gpio_access(&r,2));
    const LqStRcc f411=r;e.gpio_reset=0x55;e.syscfg_reset=true;
    CHECK(!lq_st_rcc_write_devices(&r,0x30,0x100005,&e,0x87,0));
    CHECK(!lq_st_rcc_write_devices(&r,0x10,8,&e,0x87,0));
    CHECK(!lq_st_rcc_write_devices(&r,0x30,8,&e,0x87,0));
    CHECK(!memcmp(&r,&f411,sizeof(r)) && e.gpio_reset==0x55 && e.syscfg_reset);
    CHECK(!lq_st_rcc_init_devices(&r,16000000,0,0) && !memcmp(&r,&f411,sizeof(r)));
    CHECK(!lq_st_rcc_init_devices(&r,16000000,0x87,1) && !memcmp(&r,&f411,sizeof(r)));
    printf("STM32 RCC IP: checks=%u failures=%u ports=9 gates=1 reset=edge held=blocked syscfg=1 unsupported=preserved hsi=16000000 f411Fixed=1 noCcm=1\n",checks,failures);
    return failures!=0;
}
