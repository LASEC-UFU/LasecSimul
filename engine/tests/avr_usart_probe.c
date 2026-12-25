/* Diagnostic execution of the original HardwareSerial library client.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include "gpio.h"
#include "usart.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct {LqAvrGpio gpio;LqAvrUsart uart;unsigned address;} Bus;
static int settle(Bus* b,uint64_t at){
    uint64_t due=0;int r=0;
    while(!(r=lq_avr_usart_deadline(&b->uart,&due)) && due<=at && due!=UINT64_MAX){
        if((r=lq_avr_usart_advance(&b->uart,due)) || (r=lq_avr_usart_input(&b->uart,true,lq_avr_usart_tx_level(&b->uart),due)))return r;
    }
    return r?r:lq_avr_usart_advance(&b->uart,at);
}
static int read_io(void* p,uint16_t a,uint64_t at,uint8_t* v){Bus* b=p;b->address=a;int r=settle(b,at);if(r)return r;return a>=0xc0 && a<=0xc6?lq_avr_usart_read(&b->uart,a,at,v):lq_avr_gpio_read(&b->gpio,a,at,v);}
static int write_io(void* p,uint16_t a,uint8_t v,uint64_t at){
    Bus* b=p;b->address=a;int r=settle(b,at);if(r)return r;
    r=a>=0xc0 && a<=0xc6?lq_avr_usart_write(&b->uart,a,v,at):lq_avr_gpio_write(&b->gpio,a,v,at);
    return r?r:lq_avr_usart_input(&b->uart,true,lq_avr_usart_tx_level(&b->uart),at);
}
int main(int argc,char** argv){
    if(argc!=4)return 2;
    uint8_t flash[32768],ram[2048];memset(flash,0xff,sizeof(flash));memset(ram,0xa5,sizeof(ram));
    FILE* file=fopen(argv[1],"rb");if(!file)return 2;size_t bytes=fread(flash,1,sizeof(flash),file);if(ferror(file) || !bytes || fgetc(file)!=EOF){fclose(file);return 2;}fclose(file);
    unsigned results=(unsigned)strtoul(argv[2],NULL,0),count=(unsigned)strtoul(argv[3],NULL,0);if(results<0x800100 || results>0x8008f8 || count<0x800100 || count>=0x800900)return 2;
    Bus b={0};LqAvrPrototype cpu;if(lq_avr_prototype_init(&cpu,"atmega328p",ram,sizeof(ram),0) || lq_avr_gpio_init(&b.gpio,"atmega328p") || lq_avr_usart_init(&b.uart,"atmega328p") || lq_avr_usart_input(&b.uart,true,true,0))return 2;
    cpu.io=(LqAvrPrototypeIo){&b,read_io,write_io};
    while(cpu.cycles<2000000){
        if(settle(&b,cpu.cycles))return 2;
        uint64_t lines=0;if(lq_avr_usart_irqs(&b.uart,&lines))return 2;
        for(unsigned line=17;line<=19;++line)if(lq_avr_prototype_irq(&cpu,line,(lines&(UINT64_C(1)<<line))!=0))return 2;
        unsigned selected=64;for(unsigned line=0;line<64;++line)if(cpu.irq_pending&(UINT64_C(1)<<line)){selected=line;break;}
        const uint64_t before=cpu.instructions;unsigned used=0;int status=lq_avr_prototype_step(&cpu,flash,sizeof(flash),4,&used);
        if(status){unsigned op=flash[2u*cpu.pc]|((unsigned)flash[2u*cpu.pc+1]<<8);printf("AVR HardwareSerial refused: pc=%u opcode=0x%04x status=%d cycles=%llu ioAddress=0x%x\n",2u*cpu.pc,op,status,(unsigned long long)cpu.cycles,b.address);return 1;}
        if(before==cpu.instructions && used && selected<64 && lq_avr_usart_accept_irq(&b.uart,selected,cpu.cycles))return 2;
        if(ram[count-0x800100]==8){const unsigned expected[]={0,255,85,166,10,13,127,128};for(unsigned i=0;i<8;++i)if(ram[results-0x800100+i]!=expected[i])return 1;
            if(b.uart.c!=0x2e || b.uart.ubrr!=7 || !(b.uart.a&2) || b.uart.tx_sequence!=8 || b.uart.rx_sequence!=8)return 1;
            printf("AVR HardwareSerial passed: bytes=8 payload=00ff55a60a0d7f80 format=8E2 bit=64 cycles=%llu\n",(unsigned long long)cpu.cycles);return 0;}
    }
    fprintf(stderr,"AVR HardwareSerial cycle limit\n");return 1;
}
