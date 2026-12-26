/* Independent wire vectors and buffer/IRQ oracles for AVR USART0/USART1.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "usart.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
#ifdef LQ_AVR_USART1_TEST
#define MODEL "atmega32u4"
#define OFFSET 8
#define IRQ_OFFSET 7
#else
#define MODEL "atmega328p"
#define OFFSET 0
#define IRQ_OFFSET 0
#endif
static uint16_t reg(unsigned a){return (uint16_t)(a+OFFSET);}
static int accept(LqAvrUsart* s,unsigned line,uint64_t at){return lq_avr_usart_accept_irq(s,line+IRQ_OFFSET,at);}
static void wr(LqAvrUsart* s,unsigned a,unsigned v){CHECK(!lq_avr_usart_write(s,reg(a),(uint8_t)v,s->cycle));}
static unsigned rd(LqAvrUsart* s,unsigned a){uint8_t v=0xee;CHECK(!lq_avr_usart_read(s,reg(a),s->cycle,&v));return v;}
static void advance(LqAvrUsart* s,uint64_t at){CHECK(!lq_avr_usart_advance(s,at));}
static uint64_t deadline(LqAvrUsart* s){uint64_t v=0;CHECK(!lq_avr_usart_deadline(s,&v));return v;}
static uint64_t irq(LqAvrUsart* s){uint64_t v=0;CHECK(!lq_avr_usart_irqs(s,&v));return v>>IRQ_OFFSET;}
static bool par(unsigned word,unsigned bits,unsigned p){unsigned ones=0;for(unsigned b=0;b<bits;++b)ones+=(word>>b)&1;return ((ones+(p==3?1:0))&1)!=0;}
static void setup(LqAvrUsart* s,unsigned bits,unsigned p,unsigned stops,unsigned fast,unsigned q,uint64_t origin){
    CHECK(!lq_avr_usart_init(s,MODEL));advance(s,origin);CHECK(rd(s,0xc0)==32 && rd(s,0xc2)==6);
    wr(s,0xc0,fast?2:0);wr(s,0xc4,q-1);wr(s,0xc2,((bits==9?3:bits-5)<<1)|(p<<4)|(stops==2?8:0));
    wr(s,0xc1,0xf8|(bits==9?4:0));CHECK(!lq_avr_usart_input(s,true,true,s->cycle));
}
static void input(LqAvrUsart* s,bool high,uint64_t at){CHECK(!lq_avr_usart_input(s,true,high,at));}
static uint64_t receive(LqAvrUsart* s,unsigned word,unsigned bits,unsigned p,unsigned fast,unsigned q,bool bad_parity,bool bad_stop){
    const uint64_t start=s->cycle+3*q,bit=(uint64_t)(fast?8:16)*q;
    input(s,true,start);input(s,false,start);
    for(unsigned i=0;i<bits;++i)input(s,((word>>i)&1)!=0,start+(i+1)*bit);
    unsigned stop=1+bits;
    if(p){input(s,par(word,bits,p)^bad_parity,start+stop*bit);++stop;}
    input(s,!bad_stop,start+stop*bit);
    /* First low is the first baud-generator tick strictly after the edge.
     * Reload was at origin; all fixtures below keep that known phase. */
    const uint64_t first=s->baud_due,complete=first+(fast?5:9)*q;
    advance(s,complete);input(s,true,start+(stop+1)*bit);return complete;
}
int main(void){
    unsigned tx_cases=0,rx_cases=0;
    for(unsigned bits=5;bits<=9;++bits)for(unsigned p=0;p<4;++p)if(p!=1)
    for(unsigned stops=1;stops<=2;++stops)for(unsigned fast=0;fast<=1;++fast)
    for(unsigned rate=0;rate<2;++rate)for(unsigned word=0;word<(1u<<bits);++word){
        const unsigned q=rate?137:1,slots=1+bits+(p?1:0)+stops;const uint64_t origin=rate?UINT64_C(1000000000003):0,bit=(uint64_t)(fast?8:16)*q;
        LqAvrUsart s;setup(&s,bits,p,stops,fast,q,origin);wr(&s,0xc1,(rd(&s,0xc1)&0xfe)|((word>>8)&1));
        CHECK(irq(&s)==(UINT64_C(1)<<18));wr(&s,0xc6,word);CHECK(!lq_avr_usart_tx_level(&s));
        for(unsigned i=1;i<slots;++i){
            CHECK(deadline(&s)==origin+i*bit);bool old=lq_avr_usart_tx_level(&s);advance(&s,origin+i*bit-1);CHECK(lq_avr_usart_tx_level(&s)==old);advance(&s,origin+i*bit);
            bool expected=i<=bits?((word>>(i-1))&1)!=0:i==bits+1 && p?par(word,bits,p):true;CHECK(lq_avr_usart_tx_level(&s)==expected);
            CHECK(!(rd(&s,0xc0)&64));
        }
        advance(&s,origin+slots*bit);CHECK(s.tx_sequence==1 && s.tx_completed[0]==word && (rd(&s,0xc0)&96)==96 && lq_avr_usart_tx_level(&s));
        CHECK(irq(&s)==((UINT64_C(1)<<18)|(UINT64_C(1)<<19)));CHECK(!accept(&s,19,s.cycle));CHECK(!(rd(&s,0xc0)&64));++tx_cases;
        setup(&s,bits,p,stops,fast,q,origin);receive(&s,word,bits,p,fast,q,false,false);
        CHECK((rd(&s,0xc0)&0x9c)==128 && s.rx_count==1 && s.rx_sequence==1);CHECK(((rd(&s,0xc1)>>1)&1)==(word>>8));
        CHECK(irq(&s)&(UINT64_C(1)<<17));CHECK(!accept(&s,17,s.cycle));CHECK(irq(&s)&(UINT64_C(1)<<17));CHECK(rd(&s,0xc6)==(word&255));CHECK(!(rd(&s,0xc0)&128));++rx_cases;
    }
    /* Buffered TX ignores a third holding write; disabling drains both words.
     * TXC survives a new UDR write until W1C or the TX ISR acknowledgement. */
    {
        LqAvrUsart s;setup(&s,8,0,1,0,1,0);wr(&s,0xc6,0x55);wr(&s,0xc6,0xaa);wr(&s,0xc6,0x33);CHECK(!(rd(&s,0xc0)&32));
        wr(&s,0xc1,0xf0);advance(&s,160);CHECK(s.tx_completed[0]==0x55 && s.tx_sequence==1 && s.tx_enabled);CHECK(rd(&s,0xc0)&32);
        advance(&s,320);CHECK(s.tx_completed[1]==0xaa && s.tx_sequence==2 && !s.tx_enabled && (rd(&s,0xc0)&64));
        wr(&s,0xc1,0xf8);wr(&s,0xc6,0x80);CHECK(rd(&s,0xc0)&64);wr(&s,0xc0,64);CHECK(!(rd(&s,0xc0)&64));
        wr(&s,0xc1,0x18);CHECK(!irq(&s));advance(&s,480);wr(&s,0xc1,0x58);CHECK(irq(&s)==(UINT64_C(1)<<19));
    }
    /* RX errors belong to FIFO words. A third complete word waits in the
     * shifter and can move on a read; a fourth valid start loses that third. */
    {
        LqAvrUsart s;setup(&s,8,2,2,0,3,0);
        receive(&s,0x11,8,2,0,3,true,false);receive(&s,0x22,8,2,0,3,false,true);receive(&s,0x33,8,2,0,3,false,false);
        CHECK(s.rx_count==2 && s.rx_pending_full && (rd(&s,0xc0)&28)==4);wr(&s,0xc0,28);CHECK((rd(&s,0xc0)&28)==4);
        CHECK(rd(&s,0xc6)==0x11 && (rd(&s,0xc0)&28)==16);CHECK(rd(&s,0xc6)==0x22 && !(rd(&s,0xc0)&28));CHECK(rd(&s,0xc6)==0x33);
        for(unsigned i=1;i<=4;++i)receive(&s,i,8,2,0,3,false,false);
        CHECK(rd(&s,0xc6)==1 && rd(&s,0xc6)==2 && (rd(&s,0xc0)&28)==8 && rd(&s,0xc6)==4);CHECK(!(rd(&s,0xc0)&156));
        receive(&s,0x55,8,2,0,3,true,true);wr(&s,0xc1,8);CHECK(!(rd(&s,0xc0)&156) && !s.rx_pending_full && !s.rx_stage);
    }
    /* Exhaust every 3-sample start/data vote: one wrong sample is rejected
     * as noise; two wrong samples change the recovered bit. */
    for(unsigned fast=0;fast<2;++fast)for(unsigned pattern=0;pattern<8;++pattern){
        LqAvrUsart s;setup(&s,5,0,1,fast,2,0);const unsigned S=fast?8:16,q=2;input(&s,false,0);
        const uint64_t first=q,center=first+(S/2-1)*q;
        for(unsigned i=0;i<3;++i){input(&s,((pattern>>i)&1)!=0,center+i*q-1);advance(&s,center+i*q);}
        unsigned ones=(pattern&1)+((pattern>>1)&1)+((pattern>>2)&1);
        CHECK((s.rx_stage!=0)==(ones<2));
    }
    for(unsigned fast=0;fast<2;++fast)for(unsigned pattern=0;pattern<8;++pattern){
        LqAvrUsart s;setup(&s,5,0,1,fast,2,0);const unsigned S=fast?8:16,q=2;input(&s,false,0);
        const uint64_t center=q+(S/2-1)*q,bit=S*q;advance(&s,center+2*q);
        for(unsigned i=0;i<3;++i){input(&s,((pattern>>i)&1)!=0,center+bit+i*q-1);advance(&s,center+bit+i*q);}
        input(&s,false,center+bit+2*q+1);input(&s,true,6*bit);
        const uint64_t complete=center+6*bit+2*q;advance(&s,complete-1);CHECK(!(rd(&s,0xc0)&128));advance(&s,complete);
        unsigned ones=(pattern&1)+((pattern>>1)&1)+((pattern>>2)&1);CHECK(rd(&s,0xc6)==(ones>=2?1u:0u));
    }
    /* UBRRL reloads the generator, UBRRH only changes its next reload value.
     * RX starts on the next generator tick, not directly on the wire edge. */
    {
        LqAvrUsart s;setup(&s,8,0,1,0,10,0);advance(&s,7);wr(&s,0xc5,1);CHECK(s.baud_due==10);
        advance(&s,10);CHECK(s.baud_due==276);wr(&s,0xc4,9);CHECK(s.baud_due==276);input(&s,false,11);CHECK(deadline(&s)==276);
        const LqAvrUsart before=s;CHECK(lq_avr_usart_write(&s,reg(0xc4),9,100)<0 && !memcmp(&before,&s,sizeof(s)));
        CHECK(lq_avr_usart_write(&s,reg(0xc2),0x26,100)<0 && !memcmp(&before,&s,sizeof(s)));
        CHECK(lq_avr_usart_write(&s,reg(0xc0),2,100)<0 && !memcmp(&before,&s,sizeof(s)));
        CHECK(!lq_avr_usart_input(&s,false,false,11));CHECK(deadline(&s)==UINT64_MAX);
        CHECK(!lq_avr_usart_input(&s,true,false,12));CHECK(deadline(&s)==UINT64_MAX);
        input(&s,true,13);input(&s,false,14);CHECK(deadline(&s)==276);
        wr(&s,0xc1,8);CHECK(deadline(&s)==UINT64_MAX);wr(&s,0xc1,24);CHECK(deadline(&s)==276);
    }
    /* Whole-domain partitioning, overflow and unsupported operations must
     * preserve the complete state and output. An idle generator is O(1). */
    {
        LqAvrUsart s;setup(&s,8,0,1,1,137,17);wr(&s,0xc6,0xaa);wr(&s,0xc6,0x55);LqAvrUsart split=s;advance(&s,UINT64_MAX-1);
        for(unsigned i=0;i<64;++i)advance(&split,17+(UINT64_MAX-18)/64*i);
        advance(&split,UINT64_MAX-1);CHECK(!memcmp(&s,&split,sizeof(s)));
        for(unsigned i=0;i<7;++i){const LqAvrUsart old=s;uint8_t v=0xee;int rc=0;
            switch(i){case 0:rc=lq_avr_usart_write(&s,reg(0xc3),OFFSET?1:0,s.cycle);break;case 1:rc=lq_avr_usart_write(&s,reg(0xc0),1,s.cycle);break;case 2:rc=lq_avr_usart_write(&s,reg(0xc2),0x46,s.cycle);break;
            case 3:rc=lq_avr_usart_write(&s,reg(0xc5),0xf0,s.cycle);break;case 4:rc=lq_avr_usart_write(&s,reg(0xc6),0,s.cycle);break;case 5:rc=lq_avr_usart_read(&s,reg(0xc0),UINT64_MAX,&v);break;default:rc=accept(&s,20,s.cycle);break;}
            CHECK(rc<0 && !memcmp(&s,&old,sizeof(s)) && v==0xee);
        }
    }
    /* Chip banks must not alias: U4 C0..C6 belongs to Timer4/clock.
     * UCSR1D=0 is accepted, every unsupported flow-control bit is atomic. */
    {
        LqAvrUsart s;setup(&s,8,0,1,0,1,0);const LqAvrUsart old=s;
        for(unsigned a=0xc0;a<=0xce;++a){
            const bool mapped=OFFSET?(a>=0xc8):(a<=0xc6 && a!=0xc3);
            if(mapped)continue;
            uint8_t v=0xee;CHECK(lq_avr_usart_read(&s,(uint16_t)a,100,&v)<0 && v==0xee && !memcmp(&s,&old,sizeof(s)));
            CHECK(lq_avr_usart_write(&s,(uint16_t)a,0,100)<0 && !memcmp(&s,&old,sizeof(s)));
        }
        for(unsigned line=0;line<43;++line){
            if(line>=17+IRQ_OFFSET && line<=19+IRQ_OFFSET)continue;
            CHECK(lq_avr_usart_accept_irq(&s,line,100)<0 && !memcmp(&s,&old,sizeof(s)));
        }
#ifdef LQ_AVR_USART1_TEST
        {
            for(unsigned v=1;v<256;++v)CHECK(lq_avr_usart_write(&s,0xcb,(uint8_t)v,100)<0 && !memcmp(&s,&old,sizeof(s)));
            CHECK(!lq_avr_usart_write(&s,0xcb,0,0) && !memcmp(&s,&old,sizeof(s)));
            uint8_t v=0xee;CHECK(!lq_avr_usart_read(&s,0xcb,0,&v) && !v && !memcmp(&s,&old,sizeof(s)));
        }
#endif
    }
    printf("AVR USART: txCases=%u rxCases=%u formats=5..9 parity=3 stops=2 speeds=2 FIFO=2+shift votes=3 IRQ=%u/%u/%u model=%s failures=atomic\n",tx_cases,rx_cases,17+IRQ_OFFSET,18+IRQ_OFFSET,19+IRQ_OFFSET,MODEL);return 0;
}
