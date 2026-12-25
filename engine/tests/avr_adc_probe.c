/* Execute the original analogRead library client; report unsupported resources.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include "gpio.h"
#include "adc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct {LqAvrGpio gpio;LqAvrAdc adc;unsigned address;} Bus;
static int read_io(void* p,uint16_t a,uint64_t at,uint8_t* v){Bus* b=p;b->address=a;return a>=0x78 && a<=0x7e?lq_avr_adc_read(&b->adc,a,at,v):lq_avr_gpio_read(&b->gpio,a,at,v);}
static int write_io(void* p,uint16_t a,uint8_t v,uint64_t at){Bus* b=p;b->address=a;return a>=0x78 && a<=0x7e?lq_avr_adc_write(&b->adc,a,v,at):lq_avr_gpio_write(&b->gpio,a,v,at);}
int main(int argc,char** argv){
    if(argc!=4)return 2;
    uint8_t flash[32768],ram[2048];memset(flash,0xff,sizeof(flash));memset(ram,0xa5,sizeof(ram));
    FILE* file=fopen(argv[1],"rb");if(!file)return 2;
    size_t bytes=fread(flash,1,sizeof(flash),file);if(ferror(file) || !bytes || fgetc(file)!=EOF){fclose(file);return 2;}fclose(file);
    unsigned result=(unsigned)strtoul(argv[2],NULL,0),count=(unsigned)strtoul(argv[3],NULL,0);
    if(result<0x800100 || result>0x8008f8 || count<0x800100 || count>=0x800900)return 2;
    Bus b={0};LqAvrPrototype cpu;const uint32_t uv[]={500000,1250000,2500000,4000000,0,0};
    if(lq_avr_prototype_init(&cpu,"atmega328p",ram,sizeof(ram),0) || lq_avr_gpio_init(&b.gpio,"atmega328p") || lq_avr_adc_init(&b.adc,"atmega328p") || lq_avr_adc_inputs_at(&b.adc,uv,0))return 2;
    cpu.io=(LqAvrPrototypeIo){&b,read_io,write_io};
    while(cpu.cycles<200000){
        LqAvrPrototypeRun run=lq_avr_prototype_run(&cpu,flash,sizeof(flash),1000);
        if(run.status){unsigned op=flash[2u*cpu.pc]|((unsigned)flash[2u*cpu.pc+1]<<8);
            printf("AVR analogRead refused: pc=%u opcode=0x%04x status=%d cycles=%llu ioAddress=0x%x\n",2u*cpu.pc,op,run.status,(unsigned long long)cpu.cycles,b.address);return 1;}
        if(ram[count-0x800100]==4){const unsigned expected[]={102,256,512,819};
            for(unsigned i=0;i<4;++i){unsigned at=result-0x800100+2*i;if((unsigned)ram[at]+256u*ram[at+1]!=expected[i])return 1;}
            printf("AVR analogRead passed: calls=4 codes=102,256,512,819 cycles=%llu\n",(unsigned long long)cpu.cycles);return 0;}
    }
    return 1;
}
