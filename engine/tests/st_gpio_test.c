/* RM0090 GPIO register/pad behavior. SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_gpio.h"
#include <stdio.h>
static unsigned failures,checks;
#define CHECK(x) do {++checks;if (!(x)) {fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}} while(0)
static uint32_t read32(LqStGpio *g,uint32_t at) {uint32_t v=0;CHECK(lq_st_gpio_read(g,at,4,&v));return v;}
static void write32(LqStGpio *g,uint32_t at,uint32_t v) {CHECK(lq_st_gpio_write(g,at,4,v));}
int main(void) {
    LqStGpio g;const LqStGpioConfig reset={0xa8000000,0x0c000000,0x64000000};lq_st_gpio_init(&g,reset);
    CHECK(read32(&g,0)==reset.moder && read32(&g,8)==reset.ospeedr && read32(&g,12)==reset.pupdr);
    for (unsigned pin=0;pin<16;++pin) {
        const uint32_t bit=1u<<pin,mode=1u<<(pin*2);
        write32(&g,0,mode);write32(&g,4,0);write32(&g,20,0);
        CHECK(lq_st_gpio_pad(&g,pin).enabled && !lq_st_gpio_pad(&g,pin).high);
        write32(&g,24,bit);CHECK(read32(&g,20)==bit && lq_st_gpio_pad(&g,pin).high);
        /* Set wins if both halves request the same pin. BSRR never reads ODR. */
        write32(&g,24,bit|(bit<<16));CHECK(read32(&g,20)==bit && read32(&g,24)==0);
        write32(&g,24,bit<<16);CHECK(read32(&g,20)==0);
        write32(&g,4,bit);write32(&g,24,bit);CHECK(!lq_st_gpio_pad(&g,pin).enabled);
        write32(&g,24,bit<<16);CHECK(lq_st_gpio_pad(&g,pin).enabled);
        lq_st_gpio_input(&g,pin,true);CHECK((read32(&g,16)&bit)!=0);
        write32(&g,0,mode*3);CHECK((read32(&g,16)&bit)==0);
        write32(&g,12,mode);CHECK(lq_st_gpio_pad(&g,pin).pull==0);
        write32(&g,0,0);CHECK(lq_st_gpio_pad(&g,pin).pull==1);
        write32(&g,12,mode*2);CHECK(lq_st_gpio_pad(&g,pin).pull==2);
        lq_st_gpio_input(&g,pin,false);
    }
    write32(&g,0,0);write32(&g,4,0);write32(&g,8,0);write32(&g,12,0);write32(&g,32,0);write32(&g,36,0);
    const uint32_t locked=(1u<<0)|(1u<<8)|(1u<<15);
    write32(&g,28,locked|0x10000);write32(&g,28,locked);write32(&g,28,locked|0x10000);
    CHECK((read32(&g,28)&0x10000)==0);CHECK(read32(&g,28)==(locked|0x10000));
    for(unsigned reg=0;reg<=12;reg+=4)write32(&g,reg,UINT32_MAX);
    write32(&g,32,UINT32_MAX);write32(&g,36,UINT32_MAX);
    CHECK(read32(&g,0)==(UINT32_MAX & ~0xc0030003u));CHECK(read32(&g,4)==(0xffffu & ~locked));
    CHECK(read32(&g,8)==read32(&g,0) && read32(&g,12)==read32(&g,0));
    CHECK(read32(&g,32)==0xfffffff0 && read32(&g,36)==0x0ffffff0);
    write32(&g,20,UINT32_MAX);CHECK(read32(&g,20)==0xffff); /* Data remains writable. */
    write32(&g,28,0);CHECK(read32(&g,28)==(locked|0x10000));
    lq_st_gpio_input(&g,4,true);lq_st_gpio_reset(&g);
    CHECK(read32(&g,28)==0 && read32(&g,0)==reset.moder && (read32(&g,16)&16));
    /* Wrong key/data sequence and an early read must not lock anything. */
    write32(&g,28,0x10001);write32(&g,28,2);write32(&g,28,0x10001);read32(&g,28);CHECK(!g.locked);
    write32(&g,28,0x10001);read32(&g,28);write32(&g,28,1);write32(&g,28,0x10001);read32(&g,28);CHECK(!g.locked);
    lq_st_gpio_reset(&g);write32(&g,20,0xabcd);
    CHECK(lq_st_gpio_write(&g,21,1,0x12) && read32(&g,20)==0x12cd);
    CHECK(lq_st_gpio_write(&g,26,2,0x1200) && read32(&g,20)==0xcd);
    CHECK(lq_st_gpio_write(&g,24,2,0x8000) && read32(&g,20)==0x80cd);
    uint32_t v=123;CHECK(!lq_st_gpio_read(&g,1,2,&v) && v==123);
    CHECK(!lq_st_gpio_write(&g,28,2,1) && !lq_st_gpio_write(&g,0x28,4,1));
    CHECK(!lq_st_gpio_read(&g,0,3,&v) && !lq_st_gpio_write(NULL,0,4,1));
    CHECK(!lq_st_gpio_pad(&g,16).enabled);
    printf("STM32 GPIO IP: checks=%u failures=%u modes=16 bsrr=set-priority lock=sequence lanes=preserved reset=pads-retained\n",checks,failures);
    return failures!=0;
}
