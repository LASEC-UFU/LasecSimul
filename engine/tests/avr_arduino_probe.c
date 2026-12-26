/* Diagnostic only: identify the first unsupported SDK opcode or IO resource.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include "gpio.h"
#include "timer0.h"
#include "timer1.h"
#include "timer2.h"
#include "timer4.h"
#include "adc.h"
#include "usart.h"
#include "usb.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t flash[32768],ram[2560];
typedef struct {LqAvrGpio gpio;LqAvrTimer0 timer;LqAvrTimer1 timer1,timer3;LqAvrTimer2 timer2;LqAvrTimer4 timer4;LqAvrAdc adc;LqAvrUsart usart;LqAvrUsb usb;unsigned output_writes,last_address;int leonardo;} Bus;
static int usb_address(const Bus* b,uint16_t a){return b->leonardo && (a==0x49 || a==0x52 || (a>=0xd7 && a<=0xda) || (a>=0xe0 && a<=0xe3));}
static int timer1_address(uint16_t address){return address==0x36 || address==0x6f || (address>=0x80 && address<=0x8d);}
static int timer3_address(const Bus* b,uint16_t address){return b->leonardo && (address==0x38 || address==0x71 || (address>=0x90 && address<=0x9d));}
static int timer2_address(const Bus* b,uint16_t a){return !b->leonardo && (a==0x37 || a==0x70 || (a>=0xb0 && a<=0xb6));}
static int timer4_address(const Bus* b,uint16_t a){return b->leonardo && (a==0x39 || a==0x72 || (a>=0xbe && a<=0xc4) || (a>=0xcf && a<=0xd4));}
static int adc_address(const Bus* b,uint16_t a){(void)b;return a>=0x78 && a<=0x7e;}
static int timer_address(uint16_t address){return address==0x35 || address==0x43 || (address>=0x44 && address<=0x48) || address==0x6e;}
static int read_io(void *opaque,uint16_t address,uint64_t cycle,uint8_t *value)
{Bus *b=opaque;b->last_address=address;
 if(usb_address(b,address))return lq_avr_usb_read(&b->usb,address,cycle,value);
 if(address==0x43 && !b->leonardo){LqAvrTimer0 a=b->timer;LqAvrTimer2 c=b->timer2;uint8_t first=0,second=0;
 int s=lq_avr_timer0_read(&a,address,cycle,&first);if(!s)s=lq_avr_timer2_read(&c,address,cycle,&second);
 if(!s){b->timer=a;b->timer2=c;*value=first|second;}return s;}
 return timer4_address(b,address)?lq_avr_timer4_read(&b->timer4,address,cycle*2,value):timer_address(address)?lq_avr_timer0_read(&b->timer,address,cycle,value):timer1_address(address)?lq_avr_timer1_read(&b->timer1,address,cycle,value):timer3_address(b,address)?lq_avr_timer1_read(&b->timer3,address,cycle,value):timer2_address(b,address)?lq_avr_timer2_read(&b->timer2,address,cycle,value):adc_address(b,address)?lq_avr_adc_read(&b->adc,address,cycle,value):!b->leonardo && address>=0xc0 && address<=0xc6?lq_avr_usart_read(&b->usart,address,cycle,value):lq_avr_gpio_read(&b->gpio,address,cycle,value);}
static int write_io(void *opaque,uint16_t address,uint8_t value,uint64_t cycle)
{Bus *b=opaque;b->last_address=address;int status;
 if(usb_address(b,address))return lq_avr_usb_write(&b->usb,address,value,cycle);
 if(address==0x43){LqAvrTimer0 a=b->timer;LqAvrTimer1 c=b->timer1,d=b->timer3;LqAvrTimer2 e=b->timer2;
 status=(value&0x7c) || (b->leonardo && (value&2))?-ENOTSUP:lq_avr_timer0_write(&a,address,value&0x81,cycle);
 if(!status)status=lq_avr_timer1_write(&c,address,value&0x81,cycle);
 if(!status)status=b->leonardo?lq_avr_timer1_write(&d,address,value&0x81,cycle):lq_avr_timer2_write(&e,address,value&0x82,cycle);
 if(!status){b->timer=a;b->timer1=c;b->timer3=d;b->timer2=e;}}
 else status=timer4_address(b,address)?lq_avr_timer4_write(&b->timer4,address,value,cycle*2):timer_address(address)?lq_avr_timer0_write(&b->timer,address,value,cycle):timer1_address(address)?lq_avr_timer1_write(&b->timer1,address,value,cycle):timer3_address(b,address)?lq_avr_timer1_write(&b->timer3,address,value,cycle):timer2_address(b,address)?lq_avr_timer2_write(&b->timer2,address,value,cycle):adc_address(b,address)?lq_avr_adc_write(&b->adc,address,value,cycle):!b->leonardo && address>=0xc0 && address<=0xc6?lq_avr_usart_write(&b->usart,address,value,cycle):lq_avr_gpio_write(&b->gpio,address,value,cycle);
 if(!status && address==0x25)++b->output_writes;
 return status;}
int main(int argc,char **argv)
{
    if(argc!=6)return 2;
    const int leonardo=!strcmp(argv[2],"atmega32u4");const unsigned port=leonardo?3:2,mask=leonardo?64:128;
    Bus bus={0};bus.leonardo=leonardo;LqAvrPrototype cpu;memset(flash,0xff,sizeof(flash));memset(ram,0xa5,sizeof(ram));
    FILE *file=fopen(argv[1],"rb");if(!file)return 2;
    size_t bytes=fread(flash,1,sizeof(flash),file);if(ferror(file) || !bytes || fgetc(file)!=EOF){fclose(file);return 2;}fclose(file);
    if(lq_avr_prototype_init(&cpu,argv[2],ram,leonardo?2560:2048,0) || lq_avr_gpio_init(&bus.gpio,argv[2]) || lq_avr_timer0_init(&bus.timer,argv[2]) || lq_avr_timer1_init(&bus.timer1,argv[2]) || lq_avr_adc_init(&bus.adc,argv[2]) ||
        (leonardo?(lq_avr_usb_init(&bus.usb,argv[2]) || lq_avr_timer3_init(&bus.timer3,argv[2]) || lq_avr_timer4_init(&bus.timer4,argv[2])):(lq_avr_timer2_init(&bus.timer2,argv[2]) || lq_avr_usart_init(&bus.usart,argv[2]))) ||
        lq_avr_gpio_inputs(&bus.gpio,port,(uint8_t)mask,(uint8_t)mask))return 2;
    unsigned input=(unsigned)strtoul(argv[3],NULL,0),output=(unsigned)strtoul(argv[4],NULL,0),results=(unsigned)strtoul(argv[5],NULL,0);
    if(input<0x800100 || output<0x800100 || results<0x800100 || input-0x800100>=cpu.sram_size ||
       output-0x800100>=cpu.sram_size || results-0x800100+1>=cpu.sram_size)return 2;
    ram[input-0x800100]=7;ram[output-0x800100]=8;cpu.io=(LqAvrPrototypeIo){&bus,read_io,write_io};
    while(cpu.cycles<200000){
        LqAvrPrototypeRun r=lq_avr_prototype_run(&cpu,flash,sizeof(flash),1000);
        if(r.status){
            const unsigned op=flash[2u*cpu.pc]|((unsigned)flash[2u*cpu.pc+1]<<8);
            printf("AVR Arduino probe: model=%s pc=%u opcode=0x%04x status=%d cycles=%llu ioAddress=0x%x writes=%u results=%u,%u\n",
                argv[2],2u*cpu.pc,op,r.status,(unsigned long long)cpu.cycles,bus.last_address,bus.output_writes,
                ram[results-0x800100],ram[results-0x800100+1]);
            return op==0xffff && r.status==-ENOTSUP && bus.output_writes==2 && ram[results-0x800100]==1 && !ram[results-0x800100+1]?0:1;
        }
        if(bus.output_writes>=2 && ram[results-0x800100]==1 && !ram[results-0x800100+1]){
            printf("AVR Arduino startup entered: model=%s cycles=%llu writes=%u results=1,0\n",argv[2],(unsigned long long)cpu.cycles,bus.output_writes);return 0;}
        if(bus.output_writes==1 && lq_avr_gpio_inputs(&bus.gpio,port,(uint8_t)mask,0))return 2;
    }
    fprintf(stderr,"AVR Arduino probe: cycle limit\n");return 1;
}
