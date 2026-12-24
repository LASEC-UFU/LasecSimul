/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/esp_irq.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(void)
{
    unsigned cases=0;
    const uint32_t internal=(1u<<6)|(1u<<7)|(1u<<11)|(1u<<15)|(1u<<16)|(1u<<29);
    for(unsigned model=1;model<=2;++model){
        LqEspIrq s;LqEspIrqLayout l;CHECK(lq_esp_irq_init(&s,model) && lq_esp_irq_layout(model,&l));
        CHECK(l.software==(model==1?0x3ff000dcu:0x600c0030u));
        CHECK(l.map[0]==(model==1?0x3ff00104u:0x600c2000u) && l.map[1]==(model==1?0x3ff00218u:0x600c2800u));
        CHECK(l.status[0]==(model==1?0x3ff000ecu:0x600c218cu) && l.status[1]==(model==1?0x3ff000f8u:0x600c298cu));
        CHECK(l.software_source==(model==1?24u:79u));
        uint32_t value=99;CHECK(lq_esp_irq_read(&s,l.map[0],&value) && value==16);
        CHECK(lq_esp_irq_read(&s,l.software,&value) && !value);
        for(unsigned cpu=0;cpu<2;++cpu)for(unsigned source=0;source<l.sources;++source)for(unsigned line=0;line<32;++line){
            lq_esp_irq_reset(&s);CHECK(lq_esp_irq_write(&s,l.map[cpu]+4*source,0xffffffe0u|line));
            CHECK(lq_esp_irq_read(&s,l.map[cpu]+4*source,&value) && value==line);
            if(source>=l.software_source && source<l.software_source+4)CHECK(lq_esp_irq_write(&s,l.software+4*(source-l.software_source),0xffffffffu));
            else CHECK(lq_esp_irq_source(&s,3,source,true));
            CHECK(lq_esp_irq_outputs(&s,cpu)==((internal&(1u<<line))?0u:1u<<line));
            CHECK(!lq_esp_irq_outputs(&s,1-cpu));
            CHECK(lq_esp_irq_read(&s,l.status[cpu]+4*(source/32),&value) && (value&(1u<<(source%32))));++cases;
        }
        lq_esp_irq_reset(&s);
        CHECK(lq_esp_irq_write(&s,l.map[0],3) && lq_esp_irq_write(&s,l.map[0]+4,3));
        CHECK(lq_esp_irq_source(&s,3,0,true) && lq_esp_irq_source(&s,3,1,true) && lq_esp_irq_outputs(&s,0)==8);
        CHECK(lq_esp_irq_source(&s,3,0,false) && lq_esp_irq_outputs(&s,0)==8);
        CHECK(lq_esp_irq_write(&s,l.map[0]+4,4) && lq_esp_irq_outputs(&s,0)==16);
        CHECK(lq_esp_irq_write(&s,l.map[1]+4,5) && lq_esp_irq_outputs(&s,1)==32);
        CHECK(lq_esp_irq_source(&s,1,1,false) && !lq_esp_irq_outputs(&s,0) && lq_esp_irq_outputs(&s,1)==32);
        CHECK(lq_esp_irq_read(&s,l.status[0],&value) && !value);
        CHECK(lq_esp_irq_read(&s,l.status[1],&value) && value==2);
        CHECK(lq_esp_irq_write(&s,l.software,1) && lq_esp_irq_read(&s,l.software,&value) && value==1);
        CHECK(lq_esp_irq_write(&s,l.software,0xfffffffe) && lq_esp_irq_read(&s,l.software,&value) && !value);
        LqEspIrq saved=s;value=0xdeadbeef;
        CHECK(!lq_esp_irq_read(&s,l.software+1,&value) && value==0xdeadbeef);
        CHECK(!lq_esp_irq_write(&s,l.software+1,1) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(!lq_esp_irq_source(&s,3,l.software_source,true) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(!lq_esp_irq_source(&s,4,0,true) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(!lq_esp_irq_source(&s,3,l.sources,true) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(lq_esp_irq_write(&s,l.status[1],0xffffffff) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(!lq_esp_irq_init(&s,99) && !memcmp(&s,&saved,sizeof(s)));
        CHECK(lq_esp_irq_reset_routes(&s,1) && !lq_esp_irq_outputs(&s,1));
        CHECK(lq_esp_irq_read(&s,l.status[1],&value) && value==2);
        lq_esp_irq_reset(&s);CHECK(!lq_esp_irq_outputs(&s,0) && !lq_esp_irq_outputs(&s,1) && !s.software);
    }
    for(unsigned line=0,index=0;line<32;++line){
        CHECK(lq_esp_irq_external_index(line)==((internal&(1u<<line))?-1:(int)index));if(!(internal&(1u<<line)))++index;
    }
    CHECK(lq_esp_irq_external_index(32)==-1);
    printf("ESP IRQ cases=%u OR=preserved remap=live reset=16 readback=latched invalid=unchanged\n",cases);return 0;
}
