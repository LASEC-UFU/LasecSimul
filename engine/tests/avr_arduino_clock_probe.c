/* Diagnostic only; reuse the finite peripheral bus, without SRAM injection.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define main digital_probe_unused_main
#include "avr_arduino_probe.c"
#undef main
int main(int argc,char **argv)
{
    if(argc!=3)return 2;
    Bus bus={0};bus.leonardo=!strcmp(argv[2],"atmega32u4");LqAvrPrototype cpu;
    memset(flash,0xff,sizeof(flash));memset(ram,0xa5,sizeof(ram));
    FILE* file=fopen(argv[1],"rb");if(!file)return 2;
    size_t n=fread(flash,1,sizeof(flash),file);fclose(file);if(!n)return 2;
    if(lq_avr_prototype_init(&cpu,argv[2],ram,bus.leonardo?2560:2048,0) || lq_avr_gpio_init(&bus.gpio,argv[2]) ||
       lq_avr_timer0_init(&bus.timer,argv[2]) || lq_avr_timer1_init(&bus.timer1,argv[2]) || lq_avr_adc_init(&bus.adc,argv[2]) ||
       (bus.leonardo?(lq_avr_usb_init(&bus.usb,argv[2]) || lq_avr_timer3_init(&bus.timer3,argv[2]) || lq_avr_timer4_init(&bus.timer4,argv[2])):
        (lq_avr_timer2_init(&bus.timer2,argv[2]) || lq_avr_usart_init(&bus.usart,argv[2]))))return 2;
    cpu.io=(LqAvrPrototypeIo){&bus,read_io,write_io};
    while(cpu.cycles<600000){
        uint64_t lines=0;if(lq_avr_timer0_advance(&bus.timer,cpu.cycles) || lq_avr_timer0_irqs(&bus.timer,&lines))return 2;
        cpu.irq_pending=lines;unsigned accepted=64;
        if(lines && !cpu.skip_cycles && (cpu.sreg&0x80) && !cpu.irq_delay){accepted=0;while(!(lines&(UINT64_C(1)<<accepted)))++accepted;}
        unsigned used=0;int status=lq_avr_prototype_step(&cpu,flash,sizeof(flash),4,&used);
        if(status){const unsigned op=flash[2u*cpu.pc]|((unsigned)flash[2u*cpu.pc+1]<<8);
            printf("AVR clock probe: model=%s pc=%u opcode=0x%04x status=%d cycles=%llu ioAddress=0x%x\n",argv[2],2u*cpu.pc,op,status,(unsigned long long)cpu.cycles,bus.last_address);return 1;}
        if(accepted<64 && lq_avr_timer0_accept_irq(&bus.timer,accepted,cpu.cycles))return 2;
    }
    printf("AVR clock probe: model=%s cycles=%llu limit reached\n",argv[2],(unsigned long long)cpu.cycles);return 0;
}
