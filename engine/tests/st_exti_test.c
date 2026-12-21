/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_exti.h"
#include <stdio.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
static void write32(LqStExti *e,uint32_t at,uint32_t v){CHECK(lq_st_exti_write(e,at,v));}
int main(void){
    LqStExti e;uint32_t v=123;
    for(unsigned pin=0;pin<16;++pin)for(unsigned port=0;port<9;++port){
        lq_st_exti_init(&e);const uint16_t bit=(uint16_t)(1u<<pin);
        CHECK(lq_st_exti_route_write(&e,8+(pin/4)*4,port<<((pin%4)*4)));
        write32(&e,8,bit);write32(&e,12,bit);
        lq_st_exti_sample(&e,(port+1)%9,bit);CHECK(e.pending==0);
        lq_st_exti_sample(&e,port,bit);CHECK(e.pending==bit && lq_st_exti_irq(&e)==0);
        write32(&e,0,bit);CHECK(lq_st_exti_irq(&e)==bit);write32(&e,20,bit);
        CHECK(!lq_st_exti_irq(&e));lq_st_exti_sample(&e,port,bit);CHECK(e.pending==0);
        lq_st_exti_sample(&e,port,0);CHECK(e.pending==bit);write32(&e,20,0);CHECK(e.pending==bit);
        write32(&e,20,bit);write32(&e,16,bit);CHECK(e.pending==bit && e.swier==bit);
        write32(&e,20,bit);CHECK(!e.pending && !e.swier);
        write32(&e,16,bit);CHECK(lq_st_exti_irq(&e)==bit);
        CHECK(lq_st_exti_route_read(&e,8+(pin/4)*4,&v) && v==(port<<((pin%4)*4)));
    }
    lq_st_exti_init(&e);write32(&e,0,0xffff);write32(&e,8,0xffff);
    lq_st_exti_sample(&e,0,0xffff);write32(&e,20,0x55aa);CHECK(e.pending==0xaa55);
    write32(&e,0,0);CHECK(!lq_st_exti_irq(&e) && e.pending==0xaa55);write32(&e,0,0xffff);CHECK(lq_st_exti_irq(&e)==0xaa55);
    lq_st_exti_reset(&e);CHECK(e.ports[0]==0xffff && e.levels==0xffff && !e.pending && !e.imr);
    write32(&e,8,0xffff);lq_st_exti_sample(&e,0,0xffff);CHECK(!e.pending);
    CHECK(lq_st_exti_read(&e,4,&v) && v==0);CHECK(!lq_st_exti_write(&e,4,1) && !e.pending);
    CHECK(!lq_st_exti_write(&e,0,0x10000) && !e.imr);
    CHECK(!lq_st_exti_route_write(&e,8,0x10009) && e.route[0]==0);
    CHECK(!lq_st_exti_route_write(&e,8,0x9) && e.route[0]==0);
    CHECK(!lq_st_exti_route_write(&e,9,0) && !lq_st_exti_write(&e,1,0));
    CHECK(!lq_st_exti_read(NULL,0,&v) && !lq_st_exti_read(&e,24,&v));
    printf("STM32 EXTI IP: checks=%u failures=%u pins=16 ports=9 masked=pending swier=w1s pr=w1c remap=1 reset=external-retained unsupported=refused\n",checks,failures);
    return failures!=0;
}
