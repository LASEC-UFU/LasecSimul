/* Compiled IO smoke with independent register/cycle trace.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "gpio.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
typedef struct Trace {LqAvrGpio gpio;unsigned count;uint16_t addresses[3];uint8_t values[3];uint64_t cycles[3];} Trace;
static int write(void *opaque,uint16_t address,uint8_t value,uint64_t cycle){Trace *t=opaque;if(t->count>=3)return -EOVERFLOW;const int s=lq_avr_gpio_write(&t->gpio,address,value,cycle);if(s)return s;
    t->addresses[t->count]=address;t->values[t->count]=value;t->cycles[t->count]=cycle;++t->count;return 0;}
static uint8_t flash[32768],ram[2560];
int main(int argc,char **argv){CHECK(argc==3);const LqAvrPrototypeProfile *p=lq_avr_prototype_profile(argv[1]);CHECK(p);memset(flash,0xff,sizeof(flash));FILE *f=fopen(argv[2],"rb");CHECK(f);size_t n=fread(flash,1,sizeof(flash),f);CHECK(!ferror(f) && n>0 && n<sizeof(flash));fclose(f);
    for(unsigned quantum=1;quantum<=19;++quantum){Trace t={0};CHECK(!lq_avr_gpio_init(&t.gpio,argv[1]));LqAvrPrototype s;CHECK(!lq_avr_prototype_init(&s,argv[1],ram,p->sram_bytes,0));s.r[1]=0xa5;s.io=(LqAvrPrototypeIo){&t,NULL,write};
        unsigned pending=0,turns=0,yields=0;LqAvrPrototypeRun out;
        do{pending+=quantum;out=lq_avr_prototype_run(&s,flash,sizeof(flash),pending);pending-=(unsigned)out.cycles;if(out.io){++yields;CHECK(yields==t.count);}CHECK(++turns<100);}while(!out.status);
        CHECK(out.status==-ENOTSUP && t.count==3 && yields==3 && s.io_events==3 && t.gpio.ddr[0]==0x20 && !t.gpio.port[0]);
        CHECK(t.addresses[0]==0x24 && t.addresses[1]==0x25 && t.addresses[2]==0x25 && t.values[0]==32 && t.values[1]==32 && !t.values[2]);
        CHECK(t.cycles[0]==14 && t.cycles[1]==15 && t.cycles[2]==16 && s.cycles==17 && s.instructions==12);
    }
    printf("AVR GPIO firmware: model=%s partitions=19 DDR=32 PORT=32,0 cycleIndices=14,15,16 cycles=17 instructions=12\n",argv[1]);return 0;
}
