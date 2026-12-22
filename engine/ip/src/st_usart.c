/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_usart.h"
#include "lqemu/uart.h"
#include <string.h>
#define PE 1u
#define FE 2u
#define ORE 8u
#define RXNE 32u
#define TC 64u
#define TXE 128u
#define RE 4u
#define TE 8u
#define UE 8192u
#define PCE 1024u
#define PS 512u
#define WORD9 4096u
#define OVER8 32768u
static bool enabled(const LqStUsart *u){return u->clocked && !u->held_reset && (u->cr1&UE);}
static unsigned units(const LqStUsart *u){return (u->cr1&OVER8)?((u->brr>>4)*8+(u->brr&7)):u->brr;}
static unsigned word(const LqStUsart *u){return (u->cr1&WORD9)?9:8;}
static unsigned stops(const LqStUsart *u){static const unsigned n[]={2,1,4,3};return n[(u->cr2>>12)&3];}
static void registers_reset(LqStUsart *u){
    const LqTickClock clock=u->clock;const bool gate=u->clocked,reset=u->held_reset;
    memset(u,0,sizeof(*u));u->clock=clock;u->clocked=gate;u->held_reset=reset;
    u->sr=TC|TXE;u->tx_level=u->rx_level=true;
}
bool lq_st_usart_init(LqStUsart *u,uint64_t origin,uint64_t num,uint64_t den){
    if(!u || num>UINT64_MAX/4)return false;
    LqStUsart next={0};if(!lq_tick_clock_init(&next.clock,origin,num*4,den))return false;
    registers_reset(&next);*u=next;return true;
}
static bool kick(LqStUsart *u){
    if(u->tx_active || !enabled(u) || !(u->cr1&TE) || !units(u))return true;
    if(!u->idle_pending && !u->tdr_full)return true;
    u->tx_units=units(u);u->tx_stops=stops(u);u->tx_slots=word(u)+1;u->tx_slot=0;
    u->tx_idle=u->idle_pending;u->idle_pending=false;u->tx_active=true;
    if(u->tx_idle){u->tx_level=true;u->tx_remaining=(uint64_t)u->tx_units*(u->tx_slots*4+u->tx_stops*2);return true;}
    LqClock cursor;LqUartFrame frame;
    LqUartFormat format={word(u)-((u->cr1&PCE)!=0),(u->cr1&PCE)?((u->cr1&PS)?LQ_UART_ODD:LQ_UART_EVEN):LQ_UART_NONE,u->tx_stops,false};
    // Reuse the owned UART encoder. Its unit clock is only a bit-pattern
    // template; the live peripheral clock below owns all actual timestamps.
    if(!lq_clock_init_ratio(&cursor,0,1,1) || !lq_uart_frame_build(&frame,&cursor,u->tdr,format))return false;
    u->tx_data=frame.data;u->tx_bits=frame.bits;u->tx_slots=frame.slots;
    u->tdr_full=false;u->sr|=TXE;u->tx_level=false;u->tx_remaining=(uint64_t)u->tx_units*4;return true;
}
static bool tx_boundary(LqStUsart *u){
    if(!u->tx_idle && ++u->tx_slot<=u->tx_slots){
        u->tx_level=u->tx_slot==u->tx_slots || ((u->tx_bits>>u->tx_slot)&1)!=0;
        u->tx_remaining=(uint64_t)u->tx_units*(u->tx_slot==u->tx_slots?u->tx_stops*2:4);return true;
    }
    if(!u->tx_idle){if(u->tx_sequence==UINT64_MAX)return false;++u->tx_sequence;}
    u->tx_active=false;u->tx_level=true;
    if(!kick(u))return false;
    if(!u->tx_active && !u->tdr_full)u->sr|=TC;
    return true;
}
static void rx_boundary(LqStUsart *u){
    if(u->rx_stage==0){
        if(u->rx_level){u->rx_active=false;return;}
        u->rx_stage=1;u->rx_remaining=(uint64_t)u->rx_units*4;return;
    }
    if(u->rx_stage==1){
        const unsigned data_bits=u->rx_bits-((u->cr1&PCE)!=0);
        if(u->rx_index<data_bits){if(u->rx_level)u->rx_data|=(uint16_t)(1u<<u->rx_index);u->rx_parity^=u->rx_level;}
        else u->rx_error=u->rx_level!=(u->rx_parity^((u->cr1&PS)!=0));
        if(++u->rx_index<u->rx_bits){u->rx_remaining=(uint64_t)u->rx_units*4;return;}
        u->rx_stage=2;u->rx_remaining=(uint64_t)u->rx_units*(u->rx_stops==1?3:4);return;
    }
    if(u->rx_stage==2){
        if(!u->rx_level)u->sr|=FE;
        if(u->rx_error)u->sr|=PE;
        if(u->sr&RXNE)u->sr|=ORE;else {u->rdr=u->rx_data;u->sr|=RXNE;}
        u->rx_stage=3;u->rx_remaining=(uint64_t)u->rx_units*(u->rx_stops*2-(u->rx_stops==1?1:2));return;
    }
    u->rx_active=false;
}
static bool cycles(LqStUsart *u,uint64_t ticks){
    if(!enabled(u))return true;
    while(ticks && (u->tx_active || u->rx_active)){
        uint64_t n=ticks;
        if(u->tx_active && u->tx_remaining<n)n=u->tx_remaining;
        if(u->rx_active && u->rx_remaining<n)n=u->rx_remaining;
        if(!n)return false;
        if(u->tx_active)u->tx_remaining-=n;
        if(u->rx_active)u->rx_remaining-=n;
        ticks-=n;
        if(u->tx_active && !u->tx_remaining && !tx_boundary(u))return false;
        if(u->rx_active && !u->rx_remaining)rx_boundary(u);
    }
    return true;
}
bool lq_st_usart_advance(LqStUsart *u,uint64_t now){
    if(!u)return false;
    LqStUsart next=*u;uint64_t ticks;
    if(!lq_tick_clock_advance(&next.clock,now,&ticks) || !cycles(&next,ticks))return false;
    *u=next;return true;
}
bool lq_st_usart_clock(LqStUsart *u,uint64_t now,uint64_t num,uint64_t den,bool gate,bool reset){
    if(!u || num>UINT64_MAX/4)return false;
    LqStUsart next=*u;uint64_t ticks;
    if(!lq_tick_clock_rate(&next.clock,now,num*4,den,&ticks) || !cycles(&next,ticks))return false;
    if(reset && !next.held_reset)registers_reset(&next);
    next.clocked=gate;next.held_reset=reset;if(!kick(&next))return false;*u=next;return true;
}
bool lq_st_usart_input(LqStUsart *u,bool valid,bool high,uint64_t now){
    if(!u)return false;
    LqStUsart next=*u;if(!lq_st_usart_advance(&next,now))return false;
    if(enabled(&next) && (next.cr1&RE) && units(&next) && valid && next.rx_valid && next.rx_level && !high && !next.rx_active){
        next.rx_active=true;next.rx_units=units(&next);next.rx_bits=word(&next);next.rx_stops=stops(&next);
        next.rx_stage=next.rx_index=0;next.rx_data=0;next.rx_parity=next.rx_error=false;
        next.rx_remaining=(uint64_t)next.rx_units*2;
    }
    if(!valid)next.rx_active=false;
    next.rx_valid=valid;next.rx_level=high;*u=next;return true;
}
static bool known(uint32_t at){return !(at%4) && at<=24;}
bool lq_st_usart_read(LqStUsart *u,uint32_t at,uint64_t now,uint32_t *out){
    if(!u || !out || !known(at))return false;
    LqStUsart next=*u;if(!lq_st_usart_advance(&next,now))return false;
    uint32_t value=0;
    if(next.clocked && !next.held_reset)switch(at){
        case 0:value=next.sr;next.sr_read=true;break;
        case 4:value=next.rdr;next.sr&=~RXNE;if(next.sr_read)next.sr&=~15u;next.sr_read=false;break;
        case 8:value=next.brr;break;case 12:value=next.cr1;break;case 16:value=next.cr2;break;case 20:value=next.cr3;break;default:break;
    }
    *u=next;*out=value;return true;
}
bool lq_st_usart_write(LqStUsart *u,uint32_t at,uint32_t value,uint64_t now){
    if(!u || !known(at))return false;
    LqStUsart next=*u;if(!lq_st_usart_advance(&next,now))return false;
    if(next.clocked && !next.held_reset)switch(at){
        /* SR clear macros write ~flag, including reserved/read-only ones.
         * Only the implemented write-zero-clear flags may change. */
        case 0:next.sr&=value|~(RXNE|TC);break;
        case 4:
            if(value&~511u)return false;
            next.tdr=(uint16_t)value;next.tdr_full=true;next.sr&=~TXE;
            if(next.sr_read)next.sr&=~TC;
            next.sr_read=false;break;
        case 8:if(value&~65535u || ((next.tx_active || next.rx_active) && value!=next.brr))return false;next.brr=value;break;
        case 12:{
            if(value&~(UE|WORD9|PCE|PS|OVER8|0x1e0u|TE|RE))return false;
            if((value&UE) && ((value^next.cr1)&(WORD9|PCE|PS|OVER8)) && (next.tx_active || next.rx_active))return false;
            if(!(value&UE)){next.tx_active=next.rx_active=next.tdr_full=next.idle_pending=false;next.tx_level=true;next.sr|=TXE|TC;}
            else if((value&TE) && (!(next.cr1&UE) || !(next.cr1&TE)))next.idle_pending=true;
            if(!(value&RE))next.rx_active=false;
            next.cr1=value;break;
        }
        case 16:if(value&~0x3000u || ((next.tx_active || next.rx_active) && value!=next.cr2))return false;next.cr2=value;break;
        case 20:if(value&~0x8c1u)return false;next.cr3=value;break;
        default:if(value)return false;break;
    }
    if(next.brr && (units(&next)<((next.cr1&OVER8)?8u:16u) || ((next.cr1&OVER8) && (next.brr&8))))return false;
    if(!kick(&next))return false;
    *u=next;return true;
}
bool lq_st_usart_deadline(const LqStUsart *u,uint64_t *at){
    if(!u || !at)return false;
    uint64_t ticks=UINT64_MAX;
    if(enabled(u)){if(u->tx_active)ticks=u->tx_remaining;if(u->rx_active && u->rx_remaining<ticks)ticks=u->rx_remaining;}
    if(ticks==UINT64_MAX){*at=UINT64_MAX;return true;}return lq_tick_clock_deadline(&u->clock,ticks,at);
}
bool lq_st_usart_irq(const LqStUsart *u){
    return u && enabled(u) && ((u->sr&u->cr1&0xe0u) || ((u->sr&PE) && (u->cr1&256)) ||
        ((u->sr&ORE) && (u->cr1&32)) || ((u->sr&14) && (u->cr3&1) && (u->cr3&64)));
}
bool lq_st_usart_tx_enabled(const LqStUsart *u){return u && !u->held_reset && (u->cr1&UE) && ((u->cr1&TE) || u->tx_active);}
bool lq_st_usart_tx_level(const LqStUsart *u){return !u || u->tx_level;}
bool lq_st_usart_dma_request(const LqStUsart *u,bool transmit){
    return u && enabled(u) && (u->cr1&(transmit?TE:RE)) && (u->cr3&(transmit?128:64)) && (u->sr&(transmit?TXE:RXNE));
}
bool lq_st_usart_dma_read(LqStUsart *u,unsigned size,uint64_t now,uint32_t *out){
    if(!u || !out || (size!=1 && size!=2 && size!=4))return false;
    LqStUsart next=*u;uint32_t value;
    if(!lq_st_usart_advance(&next,now) || !lq_st_usart_dma_request(&next,false) || !lq_st_usart_read(&next,4,now,&value))return false;
    *u=next;*out=value&(size==1?255u:511u);return true;
}
bool lq_st_usart_dma_write(LqStUsart *u,unsigned size,uint32_t value,uint64_t now){
    if(!u || (size!=1 && size!=2 && size!=4))return false;
    LqStUsart next=*u;
    if(!lq_st_usart_advance(&next,now) || !lq_st_usart_dma_request(&next,true) || !lq_st_usart_write(&next,4,value&(size==1?255u:511u),now))return false;
    *u=next;return true;
}
