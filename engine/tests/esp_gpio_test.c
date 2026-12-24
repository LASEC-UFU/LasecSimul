/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/esp_gpio.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(void)
{
    unsigned pad_cases=0,irq_cases=0,pins=0;
    for(unsigned model=1;model<=2;++model){
        LqEspGpio s;LqEspGpioLayout l;CHECK(lq_esp_gpio_init(&s,model) && lq_esp_gpio_layout(model,&l));
        CHECK(l.base==(model==1?0x3ff44000u:0x60004000u));CHECK(l.mux_base==(model==1?0x3ff49000u:0x60009000u));
        CHECK(l.pin_offset==(model==1?0x88u:0x74u) && l.out_matrix_offset==(model==1?0x530u:0x554u));
        CHECK(l.gpio_function==(model==1?2u:1u));
        CHECK(l.latch_mask==(model==1?UINT64_C(0xffffffffff):UINT64_C(0x3fffffffffffff)));
        CHECK(lq_esp_gpio_mux_address(model,4)==l.mux_base+(model==1?0x48u:0x14u));
        CHECK(lq_esp_gpio_mux_address(model,33)==l.mux_base+(model==1?0x20u:0x88u));
        const uint64_t absent=model==1?((UINT64_C(1)<<20)|(UINT64_C(1)<<24)|(UINT64_C(15)<<28)):(UINT64_C(15)<<22);
        CHECK(l.present==(((UINT64_C(1)<<l.pins)-1u)&~absent));
        for(unsigned pin=0;pin<l.pins;++pin){
            const uint64_t bit=UINT64_C(1)<<pin;const uint32_t mask=1u<<(pin%32);
            const uint32_t out=l.base+(pin<32?4u:0x10u),enable=l.base+(pin<32?0x20u:0x2cu);
            const uint32_t config=l.base+l.pin_offset+4*pin,matrix=l.base+l.out_matrix_offset+4*pin,mux=lq_esp_gpio_mux_address(model,pin);
            if(absent&bit){CHECK(!mux && !lq_esp_gpio_pad(&s,pin).enabled);CHECK(!lq_esp_gpio_write(&s,config,0));continue;}
            ++pins;
            for(unsigned select=0;select<2;++select)for(unsigned pull=0;pull<4;++pull)
            for(unsigned open=0;open<2;++open)for(unsigned high=0;high<2;++high)
            for(unsigned en=0;en<2;++en)for(unsigned invert=0;invert<2;++invert)for(unsigned oe_inv=0;oe_inv<2;++oe_inv){
                CHECK(lq_esp_gpio_init(&s,model));
                CHECK(lq_esp_gpio_write(&s,mux,((select?l.gpio_function:0)<<12)|((pull&1)<<8)|((pull>>1)<<7)|(1u<<9)));
                CHECK(lq_esp_gpio_write(&s,config,open<<2));
                CHECK(lq_esp_gpio_write(&s,matrix,256|(invert<<9)|(1u<<10)|(oe_inv<<11)));
                CHECK(lq_esp_gpio_write(&s,out,high?mask:0) && lq_esp_gpio_write(&s,enable,en?mask:0));
                const LqEspGpioPad p=lq_esp_gpio_pad(&s,pin);const bool output=high!=invert;
                const bool capable=model==2 || pin<34;
                CHECK(p.pull==(capable?pull:0));
                CHECK(p.enabled==(capable && select && (en!=oe_inv) && !(open && output)));
                if(capable && select)CHECK(p.high==output);
                CHECK(lq_esp_gpio_sample(&s,bit));uint32_t v=0;
                CHECK(lq_esp_gpio_read(&s,l.base+(pin<32?0x3cu:0x40u),&v) && v==mask);
                CHECK(lq_esp_gpio_write(&s,mux,(select?l.gpio_function:0)<<12));
                CHECK(lq_esp_gpio_read(&s,l.base+(pin<32?0x3cu:0x40u),&v) && !v);++pad_cases;
            }
            for(unsigned type=0;type<=5;++type)for(unsigned before=0;before<2;++before)for(unsigned after=0;after<2;++after)
            for(unsigned cpu=0;cpu<2;++cpu)for(unsigned nmi=0;nmi<2;++nmi){
                CHECK(lq_esp_gpio_init(&s,model));
                CHECK(lq_esp_gpio_write(&s,mux,(1u<<9)) && lq_esp_gpio_sample(&s,before?bit:0));
                const unsigned shift=model==1?(cpu?0:2):0;const unsigned int_enable=(1u<<(shift+nmi));
                CHECK(lq_esp_gpio_write(&s,config,(type<<7)|(int_enable<<13)));
                const uint32_t clear=l.base+(pin<32?0x4cu:0x58u);CHECK(lq_esp_gpio_write(&s,clear,mask));
                CHECK(lq_esp_gpio_sample(&s,after?bit:0));
                const bool pending=(type==1 && !before && after) || (type==2 && before && !after) ||
                    (type==3 && before!=after) || (type==4 && (!before || !after)) || (type==5 && (before || after));
                uint32_t status=0;CHECK(lq_esp_gpio_read(&s,l.base+(pin<32?0x44u:0x50u),&status) && status==(pending?mask:0));
                CHECK(lq_esp_gpio_irqs(&s,cpu)==(pending?(1u<<nmi):0));
                CHECK(lq_esp_gpio_irqs(&s,1-cpu)==((model==2 && pending)?(1u<<nmi):0));
                CHECK(lq_esp_gpio_write(&s,clear,mask));
                CHECK(lq_esp_gpio_irqs(&s,cpu)==(((type==4 && !after)||(type==5 && after))?(1u<<nmi):0));++irq_cases;
            }
        }
        CHECK(lq_esp_gpio_init(&s,model));
        CHECK(lq_esp_gpio_write(&s,l.base+8,0x200010) && lq_esp_gpio_write(&s,l.base+0x14,3));
        CHECK(s.output==UINT64_C(0x300200010));CHECK(lq_esp_gpio_write(&s,l.base+0xc,0x200000) && s.output==UINT64_C(0x300000010));
        CHECK(lq_esp_gpio_write(&s,l.base+0x24,0xffffffff) && lq_esp_gpio_write(&s,l.base+0x30,0xffffffff) && s.enable==l.latch_mask);
        CHECK(lq_esp_gpio_write(&s,l.base+0x28,0xffffffff) && lq_esp_gpio_write(&s,l.base+0x34,0xffffffff) && !s.enable);
        CHECK(lq_esp_gpio_write(&s,l.base+4,0xffffffff) && lq_esp_gpio_write(&s,l.base+0x10,0xffffffff) && s.output==l.latch_mask);
        uint32_t upper=0;CHECK(lq_esp_gpio_read(&s,l.base+0x10,&upper) && upper==(model==1?0xffu:0x3fffffu));
        LqEspGpio saved=s;uint32_t v=0x12345678;
        CHECK(!lq_esp_gpio_read(&s,l.base+3,&v) && v==0x12345678);
        CHECK(!lq_esp_gpio_read(&s,0,&v) && v==0x12345678);
        CHECK(!lq_esp_gpio_write(&s,0,1) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(!lq_esp_gpio_write(&s,l.base+3,1) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(!lq_esp_gpio_write(&s,l.base+0x38,1) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(!lq_esp_gpio_write(&s,l.base+l.pin_offset+16,6u<<7) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(!lq_esp_gpio_write(&s,l.base+l.pin_offset+16,1u<<10) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(!lq_esp_gpio_write(&s,l.base+l.out_matrix_offset+16,7) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(!lq_esp_gpio_write(&s,lq_esp_gpio_mux_address(model,4),1) && !memcmp(&s,&saved,sizeof(s)));
        if(model==2)CHECK(!lq_esp_gpio_write(&s,lq_esp_gpio_mux_address(model,4),1u<<15) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(lq_esp_gpio_write(&s,l.base+0x3c,0xffffffff) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(!lq_esp_gpio_init(&s,99) && !memcmp(&s,&saved,sizeof(s)));
    }
    CHECK(pins==79);
    printf("ESP GPIO pads=%u driveCases=%u irqCases=%u banks=both IE=gated status=W1TC invalid=unchanged\n",pins,pad_cases,irq_cases);return 0;
}
