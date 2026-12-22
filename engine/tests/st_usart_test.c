/* Async USART register/line conformance, independently expected wire bits.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_usart.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){if(failures<20)fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
static void wr(LqStUsart *u,unsigned reg,unsigned value,uint64_t at){CHECK(lq_st_usart_write(u,reg,value,at));}
static unsigned rd(LqStUsart *u,unsigned reg,uint64_t at){uint32_t value=0;CHECK(lq_st_usart_read(u,reg,at,&value));return value;}
static void begin(LqStUsart *u,unsigned cr1,unsigned cr2,unsigned brr){
    CHECK(lq_st_usart_init(u,0,1000000,1));CHECK(lq_st_usart_clock(u,0,1000000,1,true,false));
    wr(u,8,brr,0);wr(u,16,cr2,0);wr(u,12,8192|cr1,0);
}
static void formats(void){
    for(unsigned wide=0;wide<2;++wide)for(unsigned parity=0;parity<3;++parity)
    for(unsigned over=0;over<2;++over)for(unsigned stop=0;stop<4;++stop)for(unsigned pattern=0;pattern<4;++pattern){
        const unsigned data=(unsigned[]){0,0x55,0xaa,0x1ff}[pattern],second=data^0x1ff;
        const unsigned bits=(wide?9:8)-(parity!=0),mask=(1u<<bits)-1;
        const unsigned cr=(wide?4096:0)|(parity?1024:0)|(parity==2?512:0)|(over?32768:0);
        LqStUsart tx,rx;begin(&tx,cr|8,stop<<12,over?0x40:32);begin(&rx,cr|4|32,stop<<12,over?0x40:32);
        CHECK(lq_st_usart_input(&rx,true,true,0));(void)rd(&tx,0,0);wr(&tx,4,data,0);
        const unsigned stop_half=(unsigned[]){2,1,4,3}[stop];
        const uint64_t frame_ns=((wide?10u:9u)*2+stop_half)*16000u;
        unsigned received=0;bool queued=false;uint64_t now=0;
        while(tx.tx_sequence<2 || rx.rx_active){
            uint64_t a,b;CHECK(lq_st_usart_deadline(&tx,&a));CHECK(lq_st_usart_deadline(&rx,&b));now=a<b?a:b;
            CHECK(now!=UINT64_MAX);if(now==UINT64_MAX)break;
            CHECK(lq_st_usart_advance(&tx,now));
            const bool actual=lq_st_usart_tx_level(&tx);bool expected=true;
            if(now>=frame_ns && now<3*frame_ns){
                const uint64_t relative=(now-frame_ns)%frame_ns;const unsigned slot=(unsigned)(relative/32000);
                const unsigned value=now<2*frame_ns?data:second;
                if(!slot)expected=false;
                else if(slot<=bits)expected=((value>>(slot-1))&1)!=0;
                else if(parity && slot==bits+1){unsigned p=parity==2;for(unsigned i=0;i<bits;++i)p^=(value>>i)&1;expected=p!=0;}
            }
            CHECK(actual==expected);
            CHECK(lq_st_usart_input(&rx,true,actual,now));
            if(!queued && (tx.sr&128)){(void)rd(&tx,0,now);wr(&tx,4,second,now);queued=true;}
            if(rx.sr&32){CHECK(lq_st_usart_irq(&rx));CHECK(!(rd(&rx,0,now)&15));CHECK(rd(&rx,4,now)==((received?second:data)&mask));++received;CHECK(!lq_st_usart_irq(&rx));}
            CHECK(now<=3*frame_ns);
        }
        CHECK(received==2 && queued && now==3*frame_ns && (tx.sr&0xc0)==0xc0);
        CHECK(lq_st_usart_advance(&tx,now+1000000000) && tx.tx_sequence==2);
        // UE=0 must abort an active preamble in every format, even when the
        // same write also clears M/PCE/OVER8 configuration bits.
        begin(&tx,cr|8,stop<<12,over?0x40:32);wr(&tx,12,0,1);
        CHECK(!tx.tx_active && !tx.tdr_full && !lq_st_usart_tx_enabled(&tx));
    }
}
static void errors(void){
    // 8N1, bit=16 us. Deliberately leave the stop low; then overrun unread RDR.
    LqStUsart rx;begin(&rx,4|32,0,16);wr(&rx,20,1,0);CHECK(lq_st_usart_input(&rx,true,true,0));
    CHECK(lq_st_usart_input(&rx,true,false,1));CHECK(lq_st_usart_advance(&rx,160000));
    CHECK((rx.sr&0x22)==0x22 && rx.rdr==0 && lq_st_usart_irq(&rx));
    CHECK(rd(&rx,4,160000)==0 && (rx.sr&2) && !(rx.sr&32)); // no SR read: retain FE
    CHECK(rd(&rx,0,160000)&2);CHECK(rd(&rx,4,160000)==0 && !(rx.sr&15));
    CHECK(lq_st_usart_input(&rx,true,true,160001));CHECK(lq_st_usart_input(&rx,true,false,170001));
    CHECK(lq_st_usart_input(&rx,true,true,186001));CHECK(lq_st_usart_advance(&rx,330000));CHECK(rx.rdr==255 && (rx.sr&32));
    CHECK(lq_st_usart_input(&rx,true,false,340001));CHECK(lq_st_usart_input(&rx,true,true,484001));CHECK(lq_st_usart_advance(&rx,500000));
    CHECK((rx.sr&40)==40 && rx.rdr==255);CHECK(rd(&rx,0,500000)&8);CHECK(rd(&rx,4,500000)==255 && !(rx.sr&47));
    // Wrong parity on an all-zero 7E1 word. NF is outside the center-sample model.
    begin(&rx,4|1024|256,0,16);CHECK(lq_st_usart_input(&rx,true,true,0));CHECK(lq_st_usart_input(&rx,true,false,1));
    CHECK(lq_st_usart_input(&rx,true,true,128001));CHECK(lq_st_usart_advance(&rx,160000));
    CHECK((rx.sr&33)==33 && lq_st_usart_irq(&rx));
    // A false start returns high before the half-bit center and produces no RDR.
    begin(&rx,4|32,0,16);CHECK(lq_st_usart_input(&rx,true,true,0));CHECK(lq_st_usart_input(&rx,true,false,1));
    CHECK(lq_st_usart_input(&rx,true,true,1000));CHECK(lq_st_usart_advance(&rx,200000) && !(rx.sr&47));
    CHECK(lq_st_usart_input(&rx,false,false,200001));CHECK(lq_st_usart_input(&rx,true,false,200002));
    CHECK(lq_st_usart_advance(&rx,400000) && !(rx.sr&47)); // bind low without an invented start
}
static void controls(void){
    LqStUsart u;begin(&u,8|128,0,17);CHECK(lq_st_usart_irq(&u));(void)rd(&u,0,0);wr(&u,4,85,0);
    CHECK(!lq_st_usart_irq(&u) && !(u.sr&0xc0));
    const LqStUsart saved=u;uint32_t value=123;
    const unsigned bad[][2]={{8,18},{12,8192|8|16},{12,8192|8|4096},{16,0x1000},{20,0x20},{24,1},{4,512},{28,0}};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);++i)CHECK(!lq_st_usart_write(&u,bad[i][0],bad[i][1],1) && !memcmp(&u,&saved,sizeof(u)));
    CHECK(!lq_st_usart_read(&u,1,1,&value) && value==123 && !memcmp(&u,&saved,sizeof(u)));
    CHECK(!lq_st_usart_clock(&u,1,0,1,true,false) && !memcmp(&u,&saved,sizeof(u)));
    uint64_t due;CHECK(lq_st_usart_deadline(&u,&due) && due==170000);
    CHECK(lq_st_usart_clock(&u,1,2000000,1,true,false));CHECK(lq_st_usart_deadline(&u,&due) && due==85001);
    CHECK(lq_st_usart_clock(&u,1000,2000000,1,false,false));const uint64_t remaining=u.tx_remaining;
    CHECK(lq_st_usart_deadline(&u,&due) && due==UINT64_MAX);CHECK(lq_st_usart_advance(&u,1000000) && u.tx_remaining==remaining);
    CHECK(lq_st_usart_clock(&u,1000000,2000000,1,true,false));CHECK(lq_st_usart_deadline(&u,&due) && due>1000000);
    CHECK(lq_st_usart_clock(&u,1000001,2000000,1,true,true) && u.sr==0xc0 && !u.cr1 && !u.tx_active);
    CHECK(!lq_st_usart_tx_enabled(&u) && !lq_st_usart_irq(&u));
    CHECK(lq_st_usart_clock(&u,1000002,2000000,1,true,false));wr(&u,8,16,1000002);wr(&u,12,8192|8,1000002);
    wr(&u,12,0,1000003);CHECK(!u.tx_active && !lq_st_usart_tx_enabled(&u));
}
static void dma(void){
    LqStUsart u;begin(&u,8|4,0,16);uint32_t value=123;
    CHECK(!lq_st_usart_dma_request(&u,true) && !lq_st_usart_dma_read(&u,1,0,&value) && value==123);
    wr(&u,20,0xc0,0);CHECK(lq_st_usart_dma_request(&u,true) && !lq_st_usart_dma_request(&u,false));
    (void)rd(&u,0,0);
    CHECK(lq_st_usart_dma_write(&u,1,0x1a5,0) && u.tdr==0xa5 && !lq_st_usart_dma_request(&u,true));
    CHECK(lq_st_usart_advance(&u,160000) && lq_st_usart_dma_request(&u,true) && !(u.sr&64));
    CHECK(lq_st_usart_dma_write(&u,2,0x1ff,160000) && u.tdr==0x1ff);
    LqStUsart before=u;CHECK(!lq_st_usart_dma_write(&u,3,0,160000) && !memcmp(&u,&before,sizeof(u)));
    u.rdr=0x1a5;u.sr|=32|8|2;wr(&u,20,0xc1,160000);CHECK(lq_st_usart_dma_request(&u,false) && lq_st_usart_irq(&u));
    CHECK(lq_st_usart_dma_read(&u,1,160000,&value) && value==0xa5 && !(u.sr&32) && (u.sr&10)==10 && lq_st_usart_irq(&u));
    (void)rd(&u,0,160000);u.sr|=32;CHECK(lq_st_usart_dma_read(&u,4,160000,&value) && value==0x1a5 && !(u.sr&47));
    wr(&u,20,1,160000);u.sr|=8|2;CHECK(!lq_st_usart_irq(&u));wr(&u,20,65,160000);CHECK(lq_st_usart_irq(&u));
    CHECK(lq_st_usart_clock(&u,160001,1000000,1,false,false) && !lq_st_usart_dma_request(&u,true) && !lq_st_usart_dma_request(&u,false));
}
static void hal_status_masks(void){
    LqStUsart u;
    for(unsigned flags=0;flags<1024;++flags)for(unsigned clear=0;clear<4;++clear){
        CHECK(lq_st_usart_init(&u,0,1000000,1));CHECK(lq_st_usart_clock(&u,0,1000000,1,true,false));
        u.sr=flags;const uint32_t mask=((clear&1)?32u:0)|((clear&2)?64u:0);
        CHECK(lq_st_usart_write(&u,0,~mask,0) && u.sr==(flags&~mask));
        CHECK(lq_st_usart_write(&u,0,UINT32_MAX,0) && u.sr==(flags&~mask));
    }
}
int main(void){
    formats();errors();controls();dma();hal_status_masks();
    printf("STM32 USART: checks=%u failures=%u async=1 formats=48 patterns=4 doubleBuffer=1 rx=center errors=PE,FE,ORE gate=1 retime=1 rollback=1\n",checks,failures);
    return failures?1:0;
}
