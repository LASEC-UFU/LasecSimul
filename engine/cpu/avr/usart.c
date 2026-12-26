/* Independent register/buffer/serial state machine, chip USART chapters.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "usart.h"
#include <errno.h>
#include <string.h>
static uint64_t plus(uint64_t a,uint64_t b){return b>=UINT64_MAX-a?UINT64_MAX:a+b;}
static unsigned samples(const LqAvrUsart* s){return s->a&2?8:16;}
static unsigned quantum(const LqAvrUsart* s){return (unsigned)s->ubrr+1;}
static unsigned width(const LqAvrUsart* s){unsigned n=((s->c>>1)&3)|((s->b&4)?4:0);return n==7?9:n+5;}
static bool format(uint8_t b,uint8_t c){unsigned n=((c>>1)&3)|((b&4)?4:0);return !(c&0xc1) && ((c>>4)&3)!=1 && (n<4 || n==7);}
static bool busy(const LqAvrUsart* s){return s->tx_active || s->tx_full || s->rx_stage || s->rx_pending_full || s->rx_count;}
static bool valid(const LqAvrUsart* s){return s && s->model<2 && s->cycle!=UINT64_MAX && s->ubrr<4096 && !(s->a&0xbd) && format(s->b,s->c) && s->rx_count<=2 && s->rx_stage<=2;}
static uint8_t status(const LqAvrUsart* s){return (uint8_t)(s->a|(!s->tx_full?32:0)|(s->rx_count?128|s->rx_errors[0]:0));}
static bool parity(unsigned data,unsigned bits,bool odd){unsigned p=odd?1:0;for(unsigned i=0;i<bits;++i)p^=(data>>i)&1;return p!=0;}
static uint64_t due(const LqAvrUsart* s){return s->tx_due<s->rx_due?s->tx_due:s->rx_due;}
static bool start_rx(LqAvrUsart* s){
    const uint64_t ticks=(1+width(s)+((s->c&32)?1u:0u))*samples(s)+samples(s)/2+1;
    if(s->baud_due==UINT64_MAX || plus(s->baud_due,ticks*quantum(s))==UINT64_MAX)return false;
    s->rx_stage=1;s->rx_due=s->baud_due;return true;
}
static void shift_pending(LqAvrUsart* s){
    if(s->rx_pending_full && s->rx_count<2){s->rx_fifo[s->rx_count]=s->rx_pending;s->rx_errors[s->rx_count++]=s->pending_error;s->rx_pending_full=false;}
}
static bool start_tx(LqAvrUsart* s,uint64_t at){
    unsigned n=width(s),count=1+n;uint16_t data=(uint16_t)(s->tx_holding&((1u<<n)-1));
    s->tx_frame=(uint16_t)(data<<1);
    if(s->c&32){if(parity(data,n,(s->c&16)!=0))s->tx_frame|=(uint16_t)(1u<<count);++count;}
    s->tx_frame|=(uint16_t)(1u<<count++);
    if(s->c&8)s->tx_frame|=(uint16_t)(1u<<count++);
    if(plus(at,(uint64_t)count*samples(s)*quantum(s))==UINT64_MAX)return false;
    s->tx_slot=0;s->tx_slots=(uint8_t)count;s->tx_full=false;s->tx_active=true;s->tx_due=at+(uint64_t)samples(s)*quantum(s);return true;
}
int lq_avr_usart_init(LqAvrUsart* s,const char* model){
    if(!s || !model)return -EINVAL;
    if(strcmp(model,"atmega328p") && strcmp(model,"atmega32u4"))return -ENOTSUP;
    LqAvrUsart n={0};n.model=!strcmp(model,"atmega32u4");n.c=6;n.rx_high=true;n.baud_due=1;n.tx_due=n.rx_due=UINT64_MAX;*s=n;return 0;
}
static void rx_sample(LqAvrUsart* s,uint64_t at){
    if(s->rx_stage==1){
        if(s->rx_high){s->rx_stage=0;s->rx_due=UINT64_MAX;return;}
        s->rx_stage=2;s->rx_bit=s->rx_vote=s->rx_ones=0;s->rx_word=0;
        s->rx_due=plus(at,(samples(s)/2-1)*quantum(s));return;
    }
    s->rx_ones+=(uint8_t)s->rx_high;
    if(++s->rx_vote<3){s->rx_due=plus(at,quantum(s));return;}
    const bool high=s->rx_ones>=2;unsigned n=width(s),stop=1+n+((s->c&32)?1:0);
    if(!s->rx_bit && high){s->rx_stage=0;s->rx_due=UINT64_MAX;s->rx_error=0;return;}
    if(!s->rx_bit && s->rx_pending_full){s->rx_pending_full=false;s->rx_error=8;}
    if(s->rx_bit>=1 && s->rx_bit<=n){if(high)s->rx_word|=(uint16_t)(1u<<(s->rx_bit-1));}
    else if(s->rx_bit==stop){
        if(!high)s->rx_error|=16;
        s->rx_pending=s->rx_word;s->pending_error=s->rx_error;s->rx_pending_full=true;shift_pending(s);++s->rx_sequence;
        s->rx_error=0;s->rx_stage=0;s->rx_due=UINT64_MAX;return;
    }else if(s->rx_bit && high!=parity(s->rx_word,n,(s->c&16)!=0))s->rx_error|=4;
    ++s->rx_bit;s->rx_vote=s->rx_ones=0;s->rx_due=plus(at,(samples(s)-2)*quantum(s));
}
int lq_avr_usart_advance(LqAvrUsart* s,uint64_t at){
    if(!valid(s))return -EINVAL;
    if(at<s->cycle || at==UINT64_MAX)return -ERANGE;
    LqAvrUsart n=*s;
    while(due(&n)!=UINT64_MAX && due(&n)<=at){
        uint64_t event=due(&n);
        if(n.tx_due==event){
            if(++n.tx_slot==n.tx_slots){
                n.tx_completed[n.tx_sequence&1]=(uint16_t)((n.tx_frame>>1)&((1u<<width(&n))-1));++n.tx_sequence;n.tx_active=false;n.tx_due=UINT64_MAX;
                if(n.tx_full){if(!start_tx(&n,event))return -ERANGE;}
                else {n.a|=64;if(!(n.b&8))n.tx_enabled=false;}
            }else n.tx_due=plus(event,(uint64_t)samples(&n)*quantum(&n));
        }
        if(n.rx_due==event)rx_sample(&n,event);
    }
    if(n.baud_due<=at && n.baud_due!=UINT64_MAX){const uint64_t last=n.baud_due+((at-n.baud_due)/quantum(&n))*quantum(&n);n.baud_due=plus(last,quantum(&n));}
    n.cycle=at;*s=n;return 0;
}
static uint16_t address(const LqAvrUsart* s,uint16_t a){
    if(s->model){if(a<0xc8 || a>0xce)return UINT16_MAX;a-=8;}
    return a==0xc0 || a==0xc1 || a==0xc2 || (s->model && a==0xc3) || a==0xc4 || a==0xc5 || a==0xc6?a:UINT16_MAX;
}
int lq_avr_usart_read(void* opaque,uint16_t a,uint64_t at,uint8_t* out){
    LqAvrUsart* s=opaque;if(!valid(s) || !out)return -EINVAL;a=address(s,a);if(a==UINT16_MAX)return -ENOTSUP;
    LqAvrUsart n=*s;int r=lq_avr_usart_advance(&n,at);if(r)return r;uint8_t v=0;
    switch(a){case 0xc0:v=status(&n);break;case 0xc1:v=(uint8_t)((n.b&0xfd)|(n.rx_count?((n.rx_fifo[0]>>7)&2):0));break;
    case 0xc2:v=n.c;break;case 0xc4:v=(uint8_t)n.ubrr;break;case 0xc5:v=(uint8_t)(n.ubrr>>8);break;
    case 0xc6:if(n.rx_count){v=(uint8_t)n.rx_fifo[0];--n.rx_count;n.rx_fifo[0]=n.rx_fifo[1];n.rx_errors[0]=n.rx_errors[1];shift_pending(&n);}break;default:break;}
    *s=n;*out=v;return 0;
}
int lq_avr_usart_write(void* opaque,uint16_t a,uint8_t v,uint64_t at){
    LqAvrUsart* s=opaque;if(!valid(s))return -EINVAL;a=address(s,a);if(a==UINT16_MAX)return -ENOTSUP;
    if(a==0xc3 && v)return -ENOTSUP;
    LqAvrUsart n=*s;int r=lq_avr_usart_advance(&n,at);if(r)return r;
    if(a==0xc0){
        if(v&1)return -ENOTSUP;
        if(busy(&n) && ((n.a^v)&2))return -ENOTSUP;
        n.a=(uint8_t)((n.a&64&~v)|(v&2));
    }else if(a==0xc1){
        if(!format(v,n.c) || (busy(&n) && ((n.b^v)&4)))return -ENOTSUP;
        const bool enable_rx=!(n.b&16) && (v&16);
        n.b=v&0xfd;
        if(!(v&16)){n.rx_count=0;n.rx_pending_full=false;n.rx_stage=0;n.rx_due=UINT64_MAX;n.rx_error=0;}
        else if(enable_rx && n.rx_valid && !n.rx_high && !start_rx(&n))return -ERANGE;
        if(v&8){n.tx_enabled=true;if(n.tx_full && !n.tx_active && !start_tx(&n,at))return -ERANGE;}
        else if(!n.tx_active && !n.tx_full)n.tx_enabled=false;
    }else if(a==0xc2){if(!format(n.b,v) || (busy(&n) && n.c!=v))return -ENOTSUP;n.c=v;}
    else if(a==0xc4 || a==0xc5){
        if((a==0xc5 && (v&0xf0)) || busy(&n))return -ENOTSUP;
        n.ubrr=a==0xc4?(uint16_t)((n.ubrr&0xf00)|v):(uint16_t)((n.ubrr&255)|((uint16_t)v<<8));
        if(a==0xc4)n.baud_due=plus(at,quantum(&n));
    }else if(a==0xc3){ /* UCSR1D flow control disabled; no other state. */
    }else if(!n.tx_full){
        n.tx_holding=(uint16_t)(v|((n.b&1)?256:0));n.tx_full=true;
        if(n.tx_enabled && !n.tx_active && !start_tx(&n,at))return -ERANGE;
        if(n.tx_active && n.tx_full && plus(n.tx_due,(uint64_t)(2*n.tx_slots-n.tx_slot-1)*samples(&n)*quantum(&n))==UINT64_MAX)return -ERANGE;
    }
    *s=n;return 0;
}
int lq_avr_usart_input(LqAvrUsart* s,bool binding,bool high,uint64_t at){
    if(!valid(s))return -EINVAL;
    LqAvrUsart n=*s;int r=lq_avr_usart_advance(&n,at);if(r)return r;
    if(!binding){n.rx_stage=0;n.rx_due=UINT64_MAX;n.rx_error=0;}
    else if(n.rx_valid && n.rx_high && !high && (n.b&16) && !n.rx_stage){if(!start_rx(&n))return -ERANGE;}
    n.rx_valid=binding;n.rx_high=high;*s=n;return 0;
}
int lq_avr_usart_irqs(const LqAvrUsart* s,uint64_t* out){
    if(!valid(s) || !out)return -EINVAL;
    uint64_t v=0;
    unsigned first=s->model?24:17;
    if((s->b&128) && s->rx_count)v|=UINT64_C(1)<<first;
    if((s->b&32) && !s->tx_full)v|=UINT64_C(1)<<(first+1);
    if((s->b&64) && (s->a&64))v|=UINT64_C(1)<<(first+2);
    *out=v;return 0;
}
int lq_avr_usart_accept_irq(LqAvrUsart* s,unsigned line,uint64_t at){
    if(!valid(s))return -EINVAL;
    unsigned first=s->model?24:17;if(line<first || line>first+2)return -ENOTSUP;
    LqAvrUsart n=*s;int r=lq_avr_usart_advance(&n,at);if(r)return r;if(line==first+2)n.a&=0xbf;*s=n;return 0;
}
int lq_avr_usart_deadline(const LqAvrUsart* s,uint64_t* out){if(!valid(s) || !out)return -EINVAL;*out=due(s);return 0;}
bool lq_avr_usart_tx_level(const LqAvrUsart* s){return s && (!s->tx_active || ((s->tx_frame>>s->tx_slot)&1)!=0);}
