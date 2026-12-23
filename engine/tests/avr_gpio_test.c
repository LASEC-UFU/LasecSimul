/* Digital port truth table and CPU IO boundary contracts.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "gpio.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768],ram[2048];
int main(void){unsigned cases=0;
    for(unsigned model=0;model<2;++model){const char *name=model?"atmega32u4":"atmega328p";LqAvrGpio shape;CHECK(!lq_avr_gpio_init(&shape,name));
        for(unsigned p=0;p<shape.ports;++p)for(unsigned bit=0;bit<8;++bit)for(unsigned direction=0;direction<2;++direction)for(unsigned latch=0;latch<2;++latch)for(unsigned drive=0;drive<3;++drive){
            const uint8_t mask=(uint8_t)(1u<<bit);LqAvrGpio g;CHECK(!lq_avr_gpio_init(&g,name));uint8_t value=99;
            CHECK(!lq_avr_gpio_write(&g,(uint16_t)(0x25+3*p),latch?mask:0,0));
            CHECK(!lq_avr_gpio_write(&g,(uint16_t)(0x24+3*p),direction?mask:0,1));
            if(!(shape.mask[p]&mask)){CHECK(!lq_avr_gpio_read(&g,(uint16_t)(0x23+3*p),2,&value) && !(value&mask));continue;}
            if(drive){const LqAvrGpio before=g;int status=lq_avr_gpio_inputs(&g,p,mask,drive==2?mask:0);
                if(direction){CHECK(status==-EBUSY && !memcmp(&g,&before,sizeof(g)));continue;}CHECK(!status);}
            CHECK(!lq_avr_gpio_read(&g,(uint16_t)(0x23+3*p),2,&value));const int high=direction?(int)latch:drive?drive==2:(int)latch;
            CHECK(((value&mask)!=0)==high);
            CHECK(!lq_avr_gpio_write(&g,(uint16_t)(0x23+3*p),mask,3) && ((g.port[p]&mask)!=0)==!latch);++cases;
        }
        LqAvrGpio g;CHECK(!lq_avr_gpio_init(&g,name));CHECK(!lq_avr_gpio_write(&g,0x25,0xff,10));const LqAvrGpio before=g;uint8_t value=99;
        CHECK(lq_avr_gpio_read(&g,0x23,9,&value)==-ERANGE && value==99 && !memcmp(&g,&before,sizeof(g)));
        CHECK(lq_avr_gpio_write(&g,0x55,1,11)==-ENOTSUP && !memcmp(&g,&before,sizeof(g)));
    }
    LqAvrGpio g;CHECK(!lq_avr_gpio_init(&g,"atmega328p"));LqAvrPrototype s;CHECK(!lq_avr_prototype_init(&s,"atmega328p",ram,sizeof(ram),0));
    s.io=(LqAvrPrototypeIo){&g,lq_avr_gpio_read,lq_avr_gpio_write};s.r[16]=0x20;
    /* STS DDRB,r16 (two cycles), OUT PORTB,r16, IN r17,PINB. */
    const uint8_t code[]={0x00,0x93,0x24,0,0x05,0xb9,0x13,0xb1,0xff,0xff};memcpy(flash,code,sizeof(code));
    LqAvrPrototype before=s;LqAvrGpio gbefore=g;LqAvrPrototypeRun r=lq_avr_prototype_run(&s,flash,sizeof(flash),1);
    CHECK(!r.status && !r.cycles && !r.io && !memcmp(&s,&before,sizeof(s)) && !memcmp(&g,&gbefore,sizeof(g)));
    r=lq_avr_prototype_run(&s,flash,sizeof(flash),100);CHECK(!r.status && r.io && r.cycles==2 && r.instructions==1 && s.pc==2 && g.last_cycle==1 && g.ddr[0]==0x20);
    r=lq_avr_prototype_run(&s,flash,sizeof(flash),100);CHECK(r.io && r.cycles==1 && s.pc==3 && g.last_cycle==2 && g.port[0]==0x20);
    r=lq_avr_prototype_run(&s,flash,sizeof(flash),100);CHECK(r.io && r.cycles==1 && s.pc==4 && g.last_cycle==3 && s.r[17]==0x20);
    r=lq_avr_prototype_run(&s,flash,sizeof(flash),100);CHECK(r.status==-ENOTSUP && !r.cycles && !r.io);
    CHECK(!lq_avr_prototype_reset_cpu(&s,0) && s.io.opaque==&g && !s.io_events && g.port[0]==0x20);
    /* Peripheral epoch reset is explicit; CPU reset preserves its callbacks. */
    CHECK(!lq_avr_gpio_init(&g,"atmega328p"));s.io_events=UINT64_MAX;before=s;gbefore=g;
    r=lq_avr_prototype_run(&s,flash,sizeof(flash),2);CHECK(r.status==-ERANGE && !memcmp(&s,&before,sizeof(s)) && !memcmp(&g,&gbefore,sizeof(g)));
    LqAvrGpio malformed={0};malformed.ports=6;gbefore=malformed;
    CHECK(lq_avr_gpio_inputs(&malformed,5,1,1)==-EINVAL && !memcmp(&malformed,&gbefore,sizeof(malformed)));
    printf("AVR GPIO: truthCases=%u lastCycle=1,2,3 IO=yieldAfterCommit resets=separate contention=refused\n",cases);return 0;
}
