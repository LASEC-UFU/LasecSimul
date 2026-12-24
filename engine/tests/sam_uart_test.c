/* Independent wire/register vectors for the nominal SAM3X UART.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/sam_uart.h"
#include "lqemu/sam_pmc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static uint32_t rd(LqSamUart *s,uint32_t o){uint32_t v=0xdeadbeef;CHECK(lq_sam_uart_read(s,o,4,&v,s->clock.now_ns));return v;}
static void wr(LqSamUart *s,uint32_t o,uint32_t v){CHECK(lq_sam_uart_write(s,o,4,v,s->clock.now_ns));}
static uint64_t deadline(LqSamUart *s){uint64_t v=0;CHECK(lq_sam_uart_deadline(s,&v));return v;}
static void init(LqSamUart *s,uint64_t origin,unsigned par,unsigned cd,uint64_t hz){
    CHECK(lq_sam_uart_init(s,origin,hz));CHECK(lq_sam_uart_clock(s,true,hz,origin));
    wr(s,4,par<<9);wr(s,0x20,cd);wr(s,0,0x50);
}
static bool expected_parity(unsigned p,unsigned byte){
    unsigned ones=0;for(unsigned i=0;i<8;++i)ones+=(byte>>i)&1;
    switch(p){case 0:return (ones&1)!=0;case 1:return (ones&1)==0;case 2:return false;default:return true;}
}
static uint64_t ns(uint64_t ticks,uint64_t hz){return (ticks*UINT64_C(1000000000)+hz-1)/hz;}
static void reject(LqSamUart *s,uint32_t o,unsigned size,uint32_t value,uint64_t at){
    const LqSamUart before=*s;
    CHECK(!lq_sam_uart_write(s,o,size,value,at));CHECK(!memcmp(&before,s,sizeof(*s)));
}
static void receive(LqSamUart *s,unsigned byte,bool bad_parity,bool bad_stop){
    const unsigned p=(rd(s,4)>>9)&7;const uint64_t bit=(uint64_t)16*rd(s,0x20)*1000; /* 1 MHz input. */
    const uint64_t start=s->clock.now_ns;
    const uint32_t beforeReady=s->status&1;
    const uint64_t beforeSequence=s->rx_sequence;
    CHECK(lq_sam_uart_input(s,true,true,start));
    CHECK(lq_sam_uart_input(s,true,false,start));
    for(unsigned i=0;i<8;++i)CHECK(lq_sam_uart_input(s,true,((byte>>i)&1)!=0,start+(i+1)*bit));
    unsigned slots=9;
    if(p!=4){CHECK(lq_sam_uart_input(s,true,expected_parity(p,byte)^bad_parity,start+9*bit));++slots;}
    CHECK(lq_sam_uart_input(s,true,!bad_stop,start+slots*bit));
    CHECK(lq_sam_uart_advance(s,start+slots*bit+bit/2-1));
    CHECK((rd(s,0x14)&1)==beforeReady);
    CHECK(lq_sam_uart_advance(s,start+slots*bit+bit/2));
    CHECK(s->rhr==byte && s->rx_completed==byte && s->rx_sequence==beforeSequence+1 && (s->status&1));
    CHECK(lq_sam_uart_advance(s,start+(slots+1)*bit));
    CHECK(!s->rx_active);
    CHECK(lq_sam_uart_input(s,true,true,s->clock.now_ns));
}
int main(void){
    unsigned tx_vectors=0,rx_vectors=0,negative=0;
    /* The new descriptor alone may clock ID8; older PMC profiles refuse it. */
    {
        LqSamPmc s;uint32_t value;
        for(unsigned profile=0;profile<3;++profile){
            if(profile==0)lq_sam_pmc_init(&s,0);else if(profile==1)lq_sam_pmc_init_usb(&s,0);else lq_sam_pmc_init_adc(&s,0);
            const LqSamPmc before=s;
            CHECK(!lq_sam_pmc_write(&s,0x10,4,1u<<8,0) && !memcmp(&before,&s,sizeof(s)));
        }
        lq_sam_pmc_init_uart(&s,123);
        CHECK(lq_sam_pmc_write(&s,0x10,4,(1u<<8)|(15u<<11),123));
        CHECK(lq_sam_pmc_read(&s,0x18,4,&value) && value==((1u<<8)|(15u<<11)));
        CHECK(lq_sam_pmc_write(&s,0x14,4,1u<<8,123));
        CHECK(lq_sam_pmc_read(&s,0x18,4,&value) && value==(15u<<11));
        CHECK(lq_sam_pmc_write(&s,0xe4,4,0x504d4301,123));
        CHECK(lq_sam_pmc_write(&s,0x10,4,1u<<8,123));
        CHECK(lq_sam_pmc_read(&s,0x18,4,&value) && value==(15u<<11));
    }
    /* Every byte and all five parity modes, two origins, and rates which do
     * and do not have an integer nanosecond MCK period. No encoder reuse. */
    for(unsigned rate=0;rate<2;++rate)for(unsigned org=0;org<2;++org)
    for(unsigned p=0;p<5;++p)for(unsigned byte=0;byte<256;++byte){
        const uint64_t origin=org?123456789:0,hz=rate?84000000:4000000;
        const unsigned cd=rate?45:3,slots=p==4?9:10;
        LqSamUart s;init(&s,origin,p,cd,hz);CHECK((rd(&s,0x14)&0x202)==0x202);
        wr(&s,0x1c,byte);CHECK((rd(&s,0x14)&0x202)==2 && !lq_sam_uart_tx_level(&s));
        for(unsigned i=1;i<=slots;++i){
            const uint64_t at=origin+ns((uint64_t)i*16*cd,hz);CHECK(deadline(&s)==at);
            const bool old=lq_sam_uart_tx_level(&s);CHECK(lq_sam_uart_advance(&s,at-1));CHECK(lq_sam_uart_tx_level(&s)==old);
            CHECK(lq_sam_uart_advance(&s,at));
            const bool expected=i==slots || (i<=8?((byte>>(i-1))&1)!=0:expected_parity(p,byte));
            CHECK(lq_sam_uart_tx_level(&s)==expected);CHECK(!(rd(&s,0x14)&0x200));
        }
        const uint64_t end=origin+ns((uint64_t)(slots+1)*16*cd,hz);CHECK(deadline(&s)==end);
        CHECK(lq_sam_uart_advance(&s,end));CHECK((rd(&s,0x14)&0x202)==0x202 && s.tx_sequence==1);
        CHECK(deadline(&s)==UINT64_MAX);++tx_vectors;
    }
    for(unsigned org=0;org<2;++org)for(unsigned p=0;p<5;++p)for(unsigned byte=0;byte<256;++byte){
        LqSamUart s;init(&s,org?123456789:0,p,3,1000000);wr(&s,8,1|0xe0);
        CHECK(!lq_sam_uart_irq(&s));receive(&s,byte,false,false);
        CHECK(lq_sam_uart_irq(&s) && (rd(&s,0x14)&0xe1)==1);CHECK(rd(&s,0x18)==byte);
        CHECK(!lq_sam_uart_irq(&s));++rx_vectors;
    }
    /* THR/shift double buffer; a third THR write replaces the pending byte.
     * TXDIS drains exactly those two bytes, not an invented empty preamble. */
    {
        LqSamUart s;init(&s,0,4,1,1000000);wr(&s,8,2);CHECK(lq_sam_uart_irq(&s));
        wr(&s,0x1c,0x55);CHECK(lq_sam_uart_irq(&s));wr(&s,0x1c,0xaa);CHECK(!lq_sam_uart_irq(&s));
        wr(&s,0x1c,0x80);wr(&s,0,128);reject(&s,0x1c,4,0,1);
        CHECK(lq_sam_uart_advance(&s,160000));CHECK(s.tx_sequence==1 && s.tx_bits==0x100 && !s.tx_high);
        CHECK(lq_sam_uart_irq(&s) && !(rd(&s,0x14)&0x200));
        CHECK(lq_sam_uart_advance(&s,320000));CHECK(s.tx_sequence==2 && !s.tx_enabled && !(rd(&s,0x14)&0x202));
        CHECK(!lq_sam_uart_irq(&s));
        wr(&s,0,64);wr(&s,0x1c,0);wr(&s,0,8|64);CHECK(!s.tx_enabled && !s.tx_active && s.tx_high);
    }
    /* Sticky OVRE/PARE/FRAME survive RHR/SR reads, clear only RSTSTA here. */
    for(unsigned p=0;p<5;++p){
        LqSamUart s;init(&s,0,p,1,1000000);wr(&s,8,0xe1);
        receive(&s,0x55,p!=4,true);CHECK((rd(&s,0x14)&0xc0)==(p==4?0x40u:0xc0u));
        receive(&s,0xa6,false,false);CHECK(rd(&s,0x14)&0x20);CHECK(rd(&s,0x18)==0xa6);
        CHECK(lq_sam_uart_irq(&s));wr(&s,0,256);CHECK(!lq_sam_uart_irq(&s));
        CHECK(!(rd(&s,0x14)&0xe1));wr(&s,0xc,UINT32_MAX);CHECK(rd(&s,0x10)==0);
    }
    /* <=7 oversample ticks do not form a start. Loss/rebinding cannot create
     * a phantom character; a new falling edge is required. */
    for(unsigned pulse=1;pulse<=7;++pulse){
        LqSamUart s;init(&s,0,4,3,1000000);CHECK(lq_sam_uart_input(&s,true,true,0));
        CHECK(lq_sam_uart_input(&s,true,false,0));CHECK(lq_sam_uart_input(&s,true,true,pulse*3000));
        CHECK(lq_sam_uart_advance(&s,1000000));CHECK(!s.rx_active && !(rd(&s,0x14)&1));
        CHECK(lq_sam_uart_input(&s,false,false,1000000));CHECK(lq_sam_uart_input(&s,true,false,1000000));
        CHECK(deadline(&s)==UINT64_MAX);
    }
    /* RXDIS completes a qualified frame; RSTRX aborts immediately. */
    {
        LqSamUart s;init(&s,0,4,1,1000000);CHECK(lq_sam_uart_input(&s,true,true,0));CHECK(lq_sam_uart_input(&s,true,false,0));
        CHECK(lq_sam_uart_advance(&s,8000));wr(&s,0,32);
        CHECK(lq_sam_uart_input(&s,true,true,144000));CHECK(lq_sam_uart_advance(&s,160000));
        CHECK(!s.rx_enabled && s.rhr==0 && !(rd(&s,0x14)&1));CHECK(rd(&s,0x18)==0);
        wr(&s,0,16);CHECK(lq_sam_uart_input(&s,true,false,160000));wr(&s,0,4|16);
        CHECK(!s.rx_active && !s.rx_enabled && !(rd(&s,0x14)&1));
    }
    /* Pause halfway through a bit, change MCK while gated, resume at 2 MHz.
     * Exact remaining MCK counts, not wall-clock bytes or rounded baud. */
    {
        LqSamUart s;init(&s,123,4,1,1000000);wr(&s,0x1c,0x55);
        CHECK(lq_sam_uart_clock(&s,false,1000000,8123));CHECK(deadline(&s)==UINT64_MAX && !s.tx_high);
        CHECK(lq_sam_uart_clock(&s,false,2000000,1000123));CHECK(lq_sam_uart_clock(&s,true,2000000,2000123));
        CHECK(deadline(&s)==2004123);CHECK(lq_sam_uart_advance(&s,2004122) && !s.tx_high);
        CHECK(lq_sam_uart_advance(&s,2004123) && s.tx_high);
    }
    /* Fractional phase survives an active MCK change (84 -> 42 MHz). */
    {
        LqSamUart s;init(&s,0,4,1,84000000);wr(&s,0x1c,0xff);
        CHECK(lq_sam_uart_clock(&s,true,42000000,101));CHECK(deadline(&s)==280);
        CHECK(lq_sam_uart_advance(&s,279) && !s.tx_high);CHECK(lq_sam_uart_advance(&s,280) && s.tx_high);
    }
    /* Unsupported reads/writes must preserve both model and caller output,
     * including time advancement that would otherwise consume a TX edge. */
    {
        LqSamUart s;init(&s,0,4,1,1000000);wr(&s,0x1c,0x55);
        const unsigned badOffsets[]={0,8,0xc,0x1c,0x24,0x120,0x128};
        for(unsigned i=0;i<sizeof(badOffsets)/sizeof(*badOffsets);++i){
            const LqSamUart old=s;uint32_t value=0xdeadbeef;
            CHECK(!lq_sam_uart_read(&s,badOffsets[i],4,&value,16000));
            CHECK(value==0xdeadbeef && !memcmp(&old,&s,sizeof(s)));++negative;
        }
        for(unsigned o=0;o<0x128;++o)for(unsigned size=0;size<=8;++size)if((o&3) || size!=4){
            reject(&s,o,size,0,16000);const LqSamUart old=s;uint32_t v=123;
            CHECK(!lq_sam_uart_read(&s,o,size,&v,16000) && v==123 && !memcmp(&old,&s,sizeof(s)));++negative;
        }
        reject(&s,4,4,0,16000);reject(&s,4,4,0x4800,16000);reject(&s,0x20,4,2,16000);
        reject(&s,8,4,4,16000);reject(&s,0x1c,4,256,16000);reject(&s,0x120,4,1,16000);reject(&s,0x100,4,1,16000);
        reject(&s,0,4,1,16000);reject(&s,0x14,4,0,16000);reject(&s,0x124,4,0,16000);
        wr(&s,0x120,0x202);CHECK(rd(&s,0x124)==0 && (rd(&s,0x14)&0x1818)==0x1818);
        wr(&s,0,8);wr(&s,4,0);wr(&s,0x20,0);wr(&s,0,64);wr(&s,0x1c,1);CHECK(!s.tx_active);
        CHECK(lq_sam_uart_advance(&s,1));const LqSamUart before=s;
        CHECK(!lq_sam_uart_advance(&s,0) && !memcmp(&before,&s,sizeof(s)));
        CHECK(!lq_sam_uart_clock(&s,true,0,1) && !memcmp(&before,&s,sizeof(s)));
        CHECK(!lq_sam_uart_init(&s,0,0) && !memcmp(&before,&s,sizeof(s)));
    }
    printf("SAM UART tx=%u rx=%u parity=5 doubleBuffer=drain errors=sticky gate=phase negatives=%u\n",tx_vectors,rx_vectors,negative);
    return 0;
}
