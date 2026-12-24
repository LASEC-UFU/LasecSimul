/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/sam_uart.h"
#include <string.h>
#define RXRDY UINT32_C(1)
#define TXRDY UINT32_C(2)
#define ERRORS UINT32_C(0xe0)
#define TXEMPTY UINT32_C(0x200)
#define IRQ_MASK UINT32_C(0x1afb)
#define PDC_IDLE UINT32_C(0x1818)
static unsigned parity(const LqSamUart *s){return (s->mr>>9)&7;}
static bool parity_bit(unsigned mode,bool odd){return mode==3 || (mode<2 && (odd^(mode==1)));}
static uint32_t status(const LqSamUart *s){
    uint32_t v=s->status|PDC_IDLE;
    if(!s->rx_enabled)v&=~RXRDY;
    if(s->tx_enabled){if(!s->thr_full)v|=TXRDY;if(!s->thr_full && !s->tx_active)v|=TXEMPTY;}
    return v;
}
bool lq_sam_uart_init(LqSamUart *s,uint64_t origin,uint64_t hz){
    if(!s)return false;
    LqSamUart n={0};if(!lq_tick_clock_init(&n.clock,origin,hz,1))return false;
    n.tx_high=n.rx_high=true;*s=n;return true;
}
static void kick(LqSamUart *s){
    if(!s->clocked || !s->tx_enabled || s->tx_active || !s->thr_full || !s->brgr)return;
    s->tx_bits=(uint16_t)s->thr<<1;s->tx_slots=9;
    if(parity(s)!=4){
        bool odd=false;for(unsigned b=0;b<8;++b)odd^=((s->thr>>b)&1)!=0;
        if(parity_bit(parity(s),odd))s->tx_bits|=1u<<9;
        s->tx_slots=10;
    }
    s->thr_full=false;s->tx_active=true;s->tx_high=false;s->tx_slot=0;
    s->tx_remaining=(uint64_t)16*s->brgr;
}
static bool tx_boundary(LqSamUart *s){
    if(++s->tx_slot<=s->tx_slots){
        s->tx_high=s->tx_slot==s->tx_slots || ((s->tx_bits>>s->tx_slot)&1)!=0;
        s->tx_remaining=(uint64_t)16*s->brgr;return true;
    }
    if(s->tx_sequence==UINT64_MAX)return false;
    ++s->tx_sequence;s->tx_active=false;s->tx_high=true;kick(s);
    if(!s->tx_active && s->tx_disable){s->tx_enabled=false;s->tx_disable=false;}
    return true;
}
static void rx_stop(LqSamUart *s){
    s->rx_active=false;
    if(s->rx_disable){s->rx_enabled=false;s->rx_disable=false;}
}
static void rx_start(LqSamUart *s){
    s->rx_active=true;s->rx_stage=s->rx_index=0;s->rx_data=0;
    s->rx_parity=s->rx_error=false;s->rx_remaining=(uint64_t)8*s->brgr;
}
static bool rx_boundary(LqSamUart *s){
    const uint64_t bit=(uint64_t)16*s->brgr;
    if(!s->rx_stage){
        if(s->rx_high){rx_stop(s);return true;}
        s->rx_stage=1;s->rx_remaining=bit;return true;
    }
    if(s->rx_stage==1){
        if(s->rx_index<8){
            if(s->rx_high)s->rx_data|=(uint8_t)(1u<<s->rx_index);
            s->rx_parity^=s->rx_high;
        }else s->rx_error=s->rx_high!=parity_bit(parity(s),s->rx_parity);
        if(++s->rx_index==8+(unsigned)(parity(s)!=4))s->rx_stage=2;
        s->rx_remaining=bit;return true;
    }
    if(s->rx_stage==2){
        if(s->rx_sequence==UINT64_MAX)return false;
        if(s->status&RXRDY)s->status|=0x20;
        if(!s->rx_high)s->status|=0x40;
        if(s->rx_error)s->status|=0x80;
        s->rhr=s->rx_completed=s->rx_data;++s->rx_sequence;s->status|=RXRDY;
        s->rx_stage=3;s->rx_remaining=bit/2;return true;
    }
    rx_stop(s);return true;
}
static bool cycles(LqSamUart *s,uint64_t ticks){
    if(!s->clocked)return true;
    while(ticks && (s->tx_active || s->rx_active)){
        uint64_t n=ticks;
        if(s->tx_active && s->tx_remaining<n)n=s->tx_remaining;
        if(s->rx_active && s->rx_remaining<n)n=s->rx_remaining;
        if(!n)return false;
        if(s->tx_active)s->tx_remaining-=n;
        if(s->rx_active)s->rx_remaining-=n;
        ticks-=n;
        if(s->tx_active && !s->tx_remaining && !tx_boundary(s))return false;
        if(s->rx_active && !s->rx_remaining && !rx_boundary(s))return false;
    }
    return true;
}
bool lq_sam_uart_advance(LqSamUart *s,uint64_t now){
    if(!s)return false;
    LqSamUart n=*s;uint64_t ticks;
    if(!lq_tick_clock_advance(&n.clock,now,&ticks) || !cycles(&n,ticks))return false;
    *s=n;return true;
}
bool lq_sam_uart_clock(LqSamUart *s,bool gate,uint64_t hz,uint64_t now){
    if(!s)return false;
    LqSamUart n=*s;uint64_t ticks;
    if(!lq_tick_clock_rate(&n.clock,now,hz,1,&ticks) || !cycles(&n,ticks))return false;
    n.clocked=gate;kick(&n);*s=n;return true;
}
bool lq_sam_uart_input(LqSamUart *s,bool valid,bool high,uint64_t now){
    if(!s)return false;
    LqSamUart n=*s;if(!lq_sam_uart_advance(&n,now))return false;
    if(!valid || (high && n.rx_active && !n.rx_stage))rx_stop(&n);
    if(n.clocked && n.rx_enabled && !n.rx_disable && n.brgr && !n.rx_active && valid && n.rx_valid && n.rx_high && !high)rx_start(&n);
    n.rx_valid=valid;n.rx_high=high;*s=n;return true;
}
static bool pdc_register(uint32_t o){return o>=0x100 && o<=0x11c && !(o&3);}
bool lq_sam_uart_read(LqSamUart *s,uint32_t o,unsigned size,uint32_t *out,uint64_t now){
    if(!s || !out || size!=4 || (o&3))return false;
    LqSamUart n=*s;uint32_t v;
    if(!lq_sam_uart_advance(&n,now))return false;
    switch(o){
    case 4:v=n.mr;break;
    case 0x10:v=n.imr;break;
    case 0x14:v=status(&n);break;
    case 0x18:v=n.rhr;n.status&=~RXRDY;break;
    case 0x20:v=n.brgr;break;
    case 0x124:v=0;break;
    default:if(!pdc_register(o))return false;v=0;break;
    }
    *s=n;*out=v;return true;
}
static bool write(LqSamUart *s,uint32_t o,uint32_t v){
    switch(o){
    case 0:
        if(v&~UINT32_C(0x1fc))return false;
        if(v&4){s->rx_active=s->rx_enabled=s->rx_disable=false;s->status&=~RXRDY;s->rhr=0;}
        else if(v&32){if(s->rx_active)s->rx_disable=true;else s->rx_enabled=false;}
        else if(v&16){s->rx_enabled=true;s->rx_disable=false;}
        if(v&8){s->tx_active=s->tx_enabled=s->tx_disable=s->thr_full=false;s->tx_high=true;}
        else if(v&128){if(s->tx_active || s->thr_full)s->tx_disable=true;else s->tx_enabled=false;}
        else if(v&64){s->tx_enabled=true;s->tx_disable=false;}
        if(v&256)s->status&=~ERRORS;
        break;
    case 4:
        if((v&~UINT32_C(0xe00)) || ((v>>9)&7)>4 || ((s->tx_active || s->rx_active) && v!=s->mr))return false;
        s->mr=v;break;
    case 8:if(v&~IRQ_MASK)return false;s->imr|=v;break;
    case 0xc:s->imr&=~v;break; /* SDK's disable-all writes UINT32_MAX. */
    case 0x1c:
        if(v>255 || s->tx_disable)return false;
        s->thr=(uint8_t)v;s->thr_full=true;break;
    case 0x20:
        if(v>65535 || ((s->tx_active || s->rx_active) && v!=s->brgr))return false;
        s->brgr=v;break;
    case 0x120:if(v&~UINT32_C(0x202))return false;break;
    default:if(!pdc_register(o) || v)return false;break;
    }
    kick(s);return true;
}
bool lq_sam_uart_write(LqSamUart *s,uint32_t o,unsigned size,uint32_t v,uint64_t now){
    if(!s || size!=4 || (o&3))return false;
    LqSamUart n=*s;
    if(!lq_sam_uart_advance(&n,now) || !write(&n,o,v))return false;
    *s=n;return true;
}
bool lq_sam_uart_deadline(const LqSamUart *s,uint64_t *at){
    if(!s || !at)return false;
    uint64_t ticks=UINT64_MAX;
    if(s->clocked){if(s->tx_active)ticks=s->tx_remaining;if(s->rx_active && s->rx_remaining<ticks)ticks=s->rx_remaining;}
    if(ticks==UINT64_MAX){*at=UINT64_MAX;return true;}
    return lq_tick_clock_deadline(&s->clock,ticks,at);
}
bool lq_sam_uart_irq(const LqSamUart *s){return s && s->clocked && (status(s)&s->imr)!=0;}
bool lq_sam_uart_tx_level(const LqSamUart *s){return !s || s->tx_high;}
