/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_timer.h"
#include <string.h>
#define CEN 1u
#define UDIS 2u
#define URS 4u
#define OPM 8u
#define DIR 16u
#define ARPE 128u
#define CMS 96u
#define ECE 16384u
static unsigned slave_mode(const LqStTimer *t){return t->smcr&7;}
static bool encoder(const LqStTimer *t){return slave_mode(t)>0 && slave_mode(t)<4;}
static bool centered(const LqStTimer *t){return (t->cr1&CMS)!=0;}
static bool compare_direction(const LqStTimer *t){
    const unsigned cms=(t->cr1&CMS)>>5;return !cms || cms==3 || (cms==1)==((t->cr1&DIR)!=0);
}
static unsigned master_mode(const LqStTimer *t){return (t->cr2>>4)&7;}
static void trgo_pulse(LqStTimer *t,uint64_t count){
    if(!t->trgo_observed)return;
    if(UINT64_MAX-t->trgo_sequence<count){t->trgo_overflow=true;return;}
    t->trgo_sequence+=count;t->trgo_high=true;
}
static unsigned channel_config(const LqStTimer *t,unsigned c){return (t->ccmr[c/2]>>((c%2)*8))&255;}
static unsigned input_mode(const LqStTimer *t,unsigned c){return channel_config(t,c)&3;}
static bool pad_input(const LqStTimer *t,unsigned c){const unsigned m=input_mode(t,c);return m==1 || m==2;}
static unsigned input_pin(const LqStTimer *t,unsigned c){return input_mode(t,c)==2?(c^1):c;}
static unsigned filter_code(const LqStTimer *t,unsigned c){return c==4?(t->smcr>>8)&15:channel_config(t,c)>>4;}
bool lq_st_timer_uses_etr(const LqStTimer *t){
    if(!t)return false;
    if((t->smcr&ECE) || (slave_mode(t)>=4 && ((t->smcr>>4)&7)==7))return true;
    for(unsigned c=0;c<4;++c)if(!input_mode(t,c) && (channel_config(t,c)&128))return true;
    return false;
}
static bool filter_enabled(const LqStTimer *t,unsigned c){return c==4?lq_st_timer_uses_etr(t):pad_input(t,c);}
static unsigned filter_length(const LqStTimer *t,unsigned c){
    static const unsigned n[]={1,2,4,8,6,8,6,8,6,8,5,6,8,5,6,8};return n[filter_code(t,c)];
}
static unsigned filter_divisor(const LqStTimer *t,unsigned c){
    static const unsigned div[]={1,1,1,1,2,2,4,4,8,8,16,16,16,32,32,32};
    const unsigned f=filter_code(t,c);return div[f]*((f>=1 && f<=3)?1u:1u<<((t->cr1>>8)&3));
}
static void prime_input(LqStTimer *t,unsigned c){
    if(c==4){
        t->etr_div_count=0;t->etr_prescaled=((t->smcr>>12)&3)?false:((t->ti_level&16)!=0)^((t->smcr&0x8000u)!=0);
        t->filter_valid[4]=(t->ti_valid&16)!=0;t->filter_level[4]=t->etr_prescaled;t->filter_sub[4]=t->filter_count[4]=0;return;
    }
    const unsigned pin=input_pin(t,c);t->filter_valid[c]=pad_input(t,c) && (t->ti_valid&(1u<<pin))!=0;
    t->filter_level[c]=(t->ti_level&(1u<<pin))!=0;t->filter_sub[c]=t->filter_count[c]=t->capture_div[c]=0;
}
static void capture(LqStTimer *t,unsigned c,uint64_t at){
    if(t->sr&(2u<<c))t->sr|=512u<<c;
    t->ccr[c]=t->cnt;t->active_ccr[c]=t->cnt;t->sr|=2u<<c;t->capture_at_ns[c]=at;
    if(c==0 && master_mode(t)==3)trgo_pulse(t,1);
}
static void capture_event(LqStTimer *t,unsigned c,uint64_t at){
    if(!(t->ccer&(1u<<(4*c))))return;
    const unsigned div=1u<<((channel_config(t,c)>>2)&3);
    if(++t->capture_div[c]>=div){t->capture_div[c]=0;capture(t,c,at);}
}
static void input_edge(LqStTimer *t,unsigned c,bool old,bool level,uint64_t at){
    if(!pad_input(t,c) || old==level)return;
    const bool negative=(t->ccer&(2u<<(4*c)))!=0,both=(t->ccer&(8u<<(4*c)))!=0;
    if(!both && level==negative)return;
    capture_event(t,c,at);
}
static unsigned mode(const LqStTimer *t,unsigned c){return (channel_config(t,c)>>4)&7;}
static void refresh_ref(LqStTimer *t){
    for(unsigned c=0;c<4;++c){const unsigned m=mode(t,c);
        if(input_mode(t,c)){t->oc_ref[c]=false;continue;}
        if(m==4 || m==5)t->oc_ref[c]=m==5;
        else if(m>=6){const bool active=(t->cr1&DIR)?t->cnt<=t->active_ccr[c]:t->cnt<t->active_ccr[c];t->oc_ref[c]=m==6?active:!active;}
        if(!(channel_config(t,c)&128)){t->oc_cleared[c]=false;continue;}
        if(m==4 || m==5)continue;
        if(t->filter_valid[4] && t->filter_level[4])t->oc_cleared[c]=true;
        if(t->oc_cleared[c])t->oc_ref[c]=false;
    }
}
static void compare_raw(LqStTimer *t,unsigned c,uint64_t matches,bool drive,bool flag){
    if(!matches || input_mode(t,c))return;
    if(flag){t->sr|=2u<<c;if(c==0 && master_mode(t)==3)trgo_pulse(t,matches);}
    if(drive)switch(mode(t,c)){case 1:t->oc_ref[c]=true;break;case 2:t->oc_ref[c]=false;break;case 3:if(matches&1)t->oc_ref[c]=!t->oc_ref[c];break;default:break;}
}
static void compare(LqStTimer *t,unsigned c,uint64_t matches,bool drive){
    compare_raw(t,c,matches,drive,compare_direction(t));
}
static uint64_t match_ticks(const LqStTimer *t,unsigned c){
    uint64_t distance=((t->cr1&DIR)?(uint64_t)t->cnt-t->active_ccr[c]:(uint64_t)t->active_ccr[c]-t->cnt)&t->mask;
    return distance?distance:(uint64_t)t->mask+1;
}
static void registers_reset(LqStTimer *t){
    t->cr1=t->cr2=t->smcr=t->dier=t->sr=t->cnt=t->psc=t->active_psc=t->psc_count=0;
    t->arr=t->active_arr=t->mask;
    memset(t->ccmr,0,sizeof(t->ccmr));t->ccer=0;
    memset(t->ccr,0,sizeof(t->ccr));memset(t->active_ccr,0,sizeof(t->active_ccr));memset(t->oc_ref,0,sizeof(t->oc_ref));memset(t->oc_cleared,0,sizeof(t->oc_cleared));
    t->ti_valid=t->ti_level=0;t->encoder_ambiguous=0;t->itr_valid=t->itr_level=0;t->trgo_sequence=0;t->trgo_high=t->trgo_pending=t->trgo_overflow=false;t->etr_div_count=0;t->etr_prescaled=false;
    for(unsigned c=0;c<5;++c){t->filter_valid[c]=t->filter_level[c]=false;t->filter_sub[c]=t->filter_count[c]=0;}
    for(unsigned c=0;c<4;++c){t->capture_div[c]=0;t->capture_at_ns[c]=0;}
}
bool lq_st_timer_init(LqStTimer *t,unsigned bits,uint64_t origin,uint64_t num,uint64_t den){
    if(!t || (bits!=16 && bits!=32))return false;
    LqStTimer next;memset(&next,0,sizeof(next));next.mask=bits==16?0xffffu:0xffffffffu;
    if(!lq_tick_clock_init(&next.clock,origin,num,den))return false;
    registers_reset(&next);*t=next;return true;
}
static bool running(const LqStTimer *t){return t->clocked && !t->held_reset && (t->cr1&CEN) && t->active_arr;}
static bool input_active(const LqStTimer *t,unsigned c,bool level){
    if(c==4)return level;
    const unsigned bits=(t->ccer>>(4*c))&15;
    return level^((bits&2)!=0 && !(bits&8));
}
static bool internal_counting(const LqStTimer *t){
    const unsigned sms=slave_mode(t);if(!running(t) || encoder(t) || sms==7 || (t->smcr&ECE))return false;
    if(sms!=5)return true;
    const unsigned ts=(t->smcr>>4)&7,c=ts==7?4:ts==6?1:0;
    if(ts<4)return (t->itr_valid&t->itr_level&(1u<<ts))!=0;
    return filter_enabled(t,c) && t->filter_valid[c] && input_active(t,c,t->filter_level[c]);
}
static uint64_t until_update(const LqStTimer *t){
    uint64_t ticks;
    if(centered(t)){
        if(t->cr1&DIR)ticks=t->cnt?t->cnt:(uint64_t)t->active_arr*2;
        else if(t->cnt<t->active_arr)ticks=(uint64_t)t->active_arr-t->cnt;
        else ticks=(uint64_t)t->mask-t->cnt+1+t->active_arr;
    }else if(t->cr1&DIR)ticks=(uint64_t)t->cnt+1;
    else if(t->cnt<=t->active_arr)ticks=(uint64_t)t->active_arr-t->cnt+1;
    else ticks=(uint64_t)t->mask-t->cnt+1+(uint64_t)t->active_arr+1;
    return ticks*((uint64_t)t->active_psc+1)-t->psc_count;
}
static void update(LqStTimer *t,bool software){
    if(t->cr1&UDIS)return;
    t->active_psc=t->psc;t->active_arr=t->arr;
    for(unsigned c=0;c<4;++c){t->active_ccr[c]=t->ccr[c];t->oc_cleared[c]=false;}
    if(!software || !(t->cr1&URS))t->sr|=1;
    if(master_mode(t)==2)trgo_pulse(t,1);
    if(t->cr1&OPM)t->cr1&=~CEN;
}
static void reinitialize(LqStTimer *t,bool triggered){
    update(t,true);
    if(centered(t)){t->cnt=0;t->cr1&=~DIR;}else t->cnt=(t->cr1&DIR)?t->active_arr:0;
    t->psc_count=0;
    if(master_mode(t)==0 && t->trgo_observed){if(triggered)t->trgo_pending=true;else trgo_pulse(t,1);}
}
static void partial(LqStTimer *t,uint64_t cycles){
    const uint64_t total=cycles+t->psc_count,ticks=total/((uint64_t)t->active_psc+1);
    for(unsigned c=0;c<4;++c)if(match_ticks(t,c)<=ticks)compare(t,c,1,true);
    t->psc_count=(uint32_t)(total%((uint64_t)t->active_psc+1));
    t->cnt=(uint32_t)((t->cr1&DIR)?(uint64_t)t->cnt-ticks:(uint64_t)t->cnt+ticks)&t->mask;
    refresh_ref(t);
}
/* Bound work by turns, not kernel ticks or PWM periods. After the first
 * update, buffers are stable until the next MMIO/input operation. Complete
 * up/down periods can then be folded, retaining toggle parity and CMS flags. */
static void count_center(LqStTimer *t,uint64_t cycles){
    bool updated=false;
    while(cycles && running(t)){
        const bool down=(t->cr1&DIR)!=0;
        if(updated && !t->psc_count && ((!down && !t->cnt) || (down && t->cnt==t->active_arr))){
            const uint64_t period=(uint64_t)t->active_arr*2*((uint64_t)t->active_psc+1);
            const uint64_t periods=cycles/period;
            if(periods){
                cycles%=period;update(t,false);
                for(unsigned c=0;c<4;++c){const uint32_t cc=t->active_ccr[c];
                    if(cc>t->active_arr)compare_raw(t,c,periods,false,true);
                    else {const bool endpoint=!cc || cc==t->active_arr;
                        const unsigned cms=(t->cr1&CMS)>>5;
                        const bool flag=!endpoint || cms==3 || (cc==0?cms==2:cms==1);
                        compare_raw(t,c,periods*(endpoint?1u:2u),true,flag);}
                }
                refresh_ref(t);if(!cycles)return;
            }
        }
        const uint64_t first=until_update(t);
        if(cycles<first){partial(t,cycles);return;}
        const uint32_t endpoint=down?0:t->active_arr;
        partial(t,first-1);cycles-=first;t->psc_count=0;t->cnt=endpoint;
        t->cr1^=DIR;update(t,false);updated=true;
        for(unsigned c=0;c<4;++c){
            if(t->active_ccr[c]==t->cnt)compare(t,c,1,true);
            else if(!down && t->active_ccr[c]>t->active_arr)compare_raw(t,c,1,false,true);
        }
        refresh_ref(t);
    }
}
static void count(LqStTimer *t,uint64_t cycles){
    if(!running(t) || !cycles)return;
    if(centered(t)){count_center(t,cycles);return;}
    const uint64_t first=until_update(t);
    if(cycles<first){partial(t,cycles);return;}
    partial(t,first-1);cycles-=first;t->psc_count=0;update(t,false);
    t->cnt=(t->cr1&DIR)?t->active_arr:0;
    for(unsigned c=0;c<4;++c){const bool match=t->active_ccr[c]==t->cnt;if(match || t->active_ccr[c]>t->active_arr)compare(t,c,1,match);}
    refresh_ref(t);if(!running(t))return;
    const uint64_t period=((uint64_t)t->active_arr+1)*((uint64_t)t->active_psc+1);
    if(cycles>=period){const uint64_t wraps=cycles/period;cycles%=period;update(t,false);
        for(unsigned c=0;c<4;++c)compare(t,c,wraps,t->active_ccr[c]<=t->active_arr);}
    partial(t,cycles);
}
/* Filtered inputs are published as one snapshot before decoding a phase.
 * Capture precedes a reset trigger (period measurement), but follows an
 * external/encoder count pulse, matching the nominal counter-before-capture
 * convention. Input prescaling affects capture only, not the slave clock. */
static void slave_edges(LqStTimer *t,uint8_t changed){
    const unsigned sms=slave_mode(t);
    if(encoder(t)){
        if(!t->filter_valid[0] || !t->filter_valid[1] || !(changed&3))return;
        if((changed&3)==3){if(t->encoder_ambiguous!=UINT64_MAX)++t->encoder_ambiguous;return;}
        const bool a=input_active(t,0,t->filter_level[0]),b=input_active(t,1,t->filter_level[1]);
        const bool first=(changed&1)!=0,down=first?(a==b):(a!=b);
        t->cr1=(t->cr1&~DIR)|(down?DIR:0);
        if(sms==3 || (sms==1)==first)count(t,1);
    }else if(sms>=4){
        const unsigned ts=(t->smcr>>4)&7,c=ts==7?4:ts==6?1:0;
        if(ts<4)return;
        if(!(changed&(1u<<c)) || !filter_enabled(t,c) || !t->filter_valid[c])return;
        const bool level=t->filter_level[c];
        if(sms==5){if(t->cr1&CEN)t->sr|=64;return;}
        const unsigned bits=c==4?0:(t->ccer>>(4*c))&15;
        const bool active=ts==4 || (bits&8) || input_active(t,c,level);
        if(!active)return;
        t->sr|=64;
        if(sms==4)reinitialize(t,true);
        else if(sms==6)t->cr1|=CEN;
        else if(sms==7 && !(t->smcr&ECE))count(t,1);
    }
}
static void filtered_edges(LqStTimer *t,uint8_t changed,uint64_t at){
    const bool external=encoder(t) || slave_mode(t)==7 || (t->smcr&ECE);
    const bool reset=slave_mode(t)==4;
    if(external && !reset)slave_edges(t,changed);
    if(!external || reset)for(unsigned c=0;c<4;++c)if(changed&(1u<<c))input_edge(t,c,!t->filter_level[c],t->filter_level[c],at);
    if(!external || reset)slave_edges(t,changed);
    if((t->smcr&ECE) && (changed&16) && t->filter_level[4]){
        const unsigned ts=(t->smcr>>4)&7,c=ts==7?4:ts==6?1:0;
        if(slave_mode(t)!=5 || (ts<4?(t->itr_valid&t->itr_level&(1u<<ts))!=0:(t->filter_valid[c] && input_active(t,c,t->filter_level[c]))))count(t,1);
    }
    if(external && !reset)for(unsigned c=0;c<4;++c)if(changed&(1u<<c))input_edge(t,c,!t->filter_level[c],t->filter_level[c],at);
    refresh_ref(t);
}
static uint64_t filter_need(const LqStTimer *t,unsigned c){
    if(!t->clocked || t->held_reset || !filter_enabled(t,c) || !t->filter_valid[c])return UINT64_MAX;
    const bool raw=c==4?t->etr_prescaled:(t->ti_level&(1u<<input_pin(t,c)))!=0;
    if(raw==t->filter_level[c])return UINT64_MAX;
    return filter_divisor(t,c)-t->filter_sub[c]+(uint64_t)(filter_length(t,c)-t->filter_count[c]-1)*filter_divisor(t,c);
}
static uint64_t master_need(const LqStTimer *t){
    if(!t->trgo_observed)return UINT64_MAX;
    if(!t->clocked || t->held_reset)return UINT64_MAX;
    if(t->trgo_high || t->trgo_pending)return 1;
    if(!internal_counting(t))return UINT64_MAX;
    const unsigned m=master_mode(t);if(!m)return UINT64_MAX;
    if(m==1)return (t->cr1&OPM)?until_update(t):UINT64_MAX;
    if(m>=4 && mode(t,m-4)<1)return UINT64_MAX;
    uint64_t cycles=until_update(t);
    if(m==3 || m>=4){const unsigned c=m==3?0:m-4;
        if(!input_mode(t,c)){const uint64_t match=match_ticks(t,c)*((uint64_t)t->active_psc+1)-t->psc_count;if(match<cycles)cycles=match;}}
    return cycles;
}
bool lq_st_timer_trgo_level(const LqStTimer *t){
    if(!t || t->held_reset)return false;
    const unsigned m=master_mode(t);
    if(!m || m==2 || m==3)return t->trgo_high;
    if(m>=4)return t->oc_ref[m-4];
    if(t->cr1&CEN)return true;
    if(slave_mode(t)==5){const unsigned ts=(t->smcr>>4)&7,c=ts==7?4:ts==6?1:0;
        return ts<4?(t->itr_valid&t->itr_level&(1u<<ts))!=0:t->filter_valid[c] && input_active(t,c,t->filter_level[c]);}
    return false;
}
static bool advance_cycles(LqStTimer *t,uint64_t cycles,const LqTickClock *before){
    uint64_t consumed=0;
    while(cycles){
        uint64_t step=cycles;const uint64_t master=master_need(t);if(master<step)step=master;
        for(unsigned c=0;c<5;++c){const uint64_t need=filter_need(t,c);if(need<step)step=need;}
        if(t->clocked && !t->held_reset){
            t->trgo_high=false;
            if(t->trgo_pending){t->trgo_pending=false;trgo_pulse(t,1);}
        }
        if(internal_counting(t))count(t,step);
        cycles-=step;consumed+=step;
        if(!t->clocked || t->held_reset)continue;
        uint8_t changed=0;
        for(unsigned c=0;c<5;++c){
            if(!filter_enabled(t,c) || !t->filter_valid[c])continue;
            const unsigned div=filter_divisor(t,c),sub=(unsigned)(step%div)+t->filter_sub[c];
            const uint64_t samples=step/div+sub/div;t->filter_sub[c]=sub%div;
            const bool raw=c==4?t->etr_prescaled:(t->ti_level&(1u<<input_pin(t,c)))!=0;
            if(raw==t->filter_level[c]){t->filter_count[c]=0;continue;}
            t->filter_count[c]+=(uint32_t)samples;
            if(t->filter_count[c]>=filter_length(t,c)){
                t->filter_level[c]=raw;t->filter_count[c]=0;changed|=(uint8_t)(1u<<c);
            }
        }
        if(changed){uint64_t at;if(!lq_tick_clock_deadline(before,consumed,&at))return false;filtered_edges(t,changed,at);}
    }
    return true;
}
bool lq_st_timer_advance(LqStTimer *t,uint64_t now){
    if(!t)return false;
    LqStTimer next=*t;const LqTickClock before=t->clock;uint64_t cycles;
    if(!lq_tick_clock_advance(&next.clock,now,&cycles))return false;
    if(!advance_cycles(&next,cycles,&before))return false;
    if(next.trgo_overflow)return false;
    *t=next;return true;
}
bool lq_st_timer_clock(LqStTimer *t,uint64_t now,uint64_t num,uint64_t den,bool gate,bool reset){
    if(!t)return false;
    LqStTimer next=*t;const LqTickClock before=t->clock;uint64_t cycles;
    if(!lq_tick_clock_rate(&next.clock,now,num,den,&cycles))return false;
    if(!advance_cycles(&next,cycles,&before))return false;
    if(reset && !next.held_reset)registers_reset(&next);
    next.clocked=gate;next.held_reset=reset;*t=next;return true;
}
bool lq_st_timer_inputs(LqStTimer *t,uint8_t valid,uint8_t levels,uint64_t now){
    if(!t || (valid&~31u) || (levels&~31u))return false;
    LqStTimer next=*t;if(!lq_st_timer_advance(&next,now))return false;
    const uint8_t changed=next.ti_level^levels;next.ti_valid=valid;next.ti_level=levels;
    for(unsigned c=0;c<4;++c){
        if(!pad_input(&next,c))continue;
        const unsigned pin=input_pin(&next,c);
        if(!(valid&(1u<<pin)) || !next.filter_valid[c] || !next.clocked || next.held_reset)prime_input(&next,c);
        else if(changed&(1u<<pin))next.filter_count[c]=0;
    }
    if(lq_st_timer_uses_etr(&next)){
        if(!(valid&16) || !next.filter_valid[4] || !next.clocked || next.held_reset)prime_input(&next,4);
        else if(changed&16){
            const bool active=((levels&16)!=0)^((next.smcr&0x8000u)!=0),old=next.etr_prescaled;
            const unsigned div=1u<<((next.smcr>>12)&3);
            if(div==1)next.etr_prescaled=active;
            else if(active){next.etr_div_count=(next.etr_div_count+1)%div;next.etr_prescaled=(next.etr_div_count&(div/2))!=0;}
            if(old!=next.etr_prescaled)next.filter_count[4]=0;
        }
    }else next.filter_valid[4]=false;
    refresh_ref(&next);if(next.trgo_overflow)return false;*t=next;return true;
}
static bool known(uint32_t at){
    switch(at){case 0:case 4:case 8:case 12:case 16:case 20:case 24:case 28:case 32:
    case 36:case 40:case 44:case 52:case 56:case 60:case 64:case 72:case 76:case 80:return true;default:return false;}
}
bool lq_st_timer_read(LqStTimer *t,uint32_t at,uint64_t now,uint32_t *out){
    if(!t || !out || !known(at))return false;
    LqStTimer next=*t;if(!lq_st_timer_advance(&next,now))return false;
    uint32_t value=0;
    if(next.clocked && !next.held_reset)switch(at){
        case 0:value=next.cr1;break;case 4:value=next.cr2;break;case 8:value=next.smcr;break;case 12:value=next.dier;break;case 16:value=next.sr;break;
        case 36:value=next.cnt;break;case 40:value=next.psc;break;case 44:value=next.arr;break;default:break;
        case 24:case 28:value=next.ccmr[(at-24)/4];break;case 32:value=next.ccer;break;
        case 52:case 56:case 60:case 64:{const unsigned c=(at-52)/4;value=next.ccr[c];if(input_mode(&next,c))next.sr&=~(2u<<c);break;}
    }
    *t=next;*out=value;return true;
}
bool lq_st_timer_write(LqStTimer *t,uint32_t at,uint32_t value,uint64_t now){
    if(!t || !known(at))return false;
    LqStTimer next=*t;if(!lq_st_timer_advance(&next,now))return false;
    if(next.clocked && !next.held_reset)switch(at){
    case 0:
        if((value&~0x3ffu) || (value&0x300u)==0x300u)return false;
        if(!centered(&next) && (value&CMS)){
            if((next.cr1&CEN) || ((value^next.cr1)&DIR))return false;
        }
        if(encoder(&next) && (value&CMS))return false;
        if(centered(&next) || encoder(&next))value=(value&~DIR)|(next.cr1&DIR);
        if(!(value&ARPE) && (next.cr1&ARPE))next.active_arr=next.arr;
        next.cr1=value;
        for(unsigned c=0;c<5;++c)if(filter_enabled(&next,c))next.filter_sub[c]%=filter_divisor(&next,c);
        break;
    case 4:
        if(value&~0x70u)return false;
        if(value!=next.cr2)next.trgo_high=next.trgo_pending=false;
        next.cr2=value;break;
    case 8:{
        const unsigned sms=value&7,ts=(value>>4)&7;
        if(value&~0xff77u)return false;
        for(unsigned c=0;c<4;++c)if(input_mode(&next,c)==3 && (ts>=4 || !(next.itr_valid&(1u<<ts))))return false;
        if(sms>=4 && ((ts<4 && !(next.itr_valid&(1u<<ts))) || (sms==5 && ts==4)))return false;
        if(slave_mode(&next)>=4 && sms>=4 && ((value^next.smcr)&0x70u))return false;
        if(sms>0 && sms<4 && ((next.cr1&CMS) || (next.ccer&0x88u) || (value&ECE)))return false;
        if((value&ECE) && sms>=4 && sms<=6 && ts==7)return false;
        for(unsigned c=0;c<4;++c)if(!input_mode(&next,c) && (channel_config(&next,c)&128) && (value&0x7000u))return false;
        if((value^next.smcr)&0xbf00u)next.filter_valid[4]=false;
        next.smcr=value;break;
    }
    case 12:if(value&~0x5fu)return false;next.dier=value;break;
    case 16:next.sr&=value&0x1e5fu;break;
    case 20:
        if(value&~0x5fu)return false;
        if(value&64)next.sr|=64;
        if(value&1)reinitialize(&next,false);
        for(unsigned c=0;c<4;++c)if(value&(2u<<c)){if(input_mode(&next,c))capture(&next,c,now);else compare_raw(&next,c,1,false,true);}
        break;
    case 24:case 28:
        if(value&~0xffffu)return false;
        for(unsigned local=0;local<2;++local){const unsigned c=((at-24)/4)*2+local,old=channel_config(&next,c);unsigned v=(value>>(8*local))&255;
            if(next.ccer&(1u<<(4*c)))v=(v&~3u)|(old&3u);
            const unsigned ts=(next.smcr>>4)&7;
            if(((v&3)==3 && (ts>=4 || !(next.itr_valid&(1u<<ts)))) || (!(v&3) && (v&~0xfcu)))return false;
            if(!(v&3) && (v&128) && (next.smcr&0x7000u))return false;
            next.ccmr[c/2]=(next.ccmr[c/2]&~(255u<<(8*local)))|(v<<(8*local));
            if(v!=old)prime_input(&next,c);
        }
        for(unsigned c=0;c<4;++c)if(!input_mode(&next,c) && !(channel_config(&next,c)&8))next.active_ccr[c]=next.ccr[c];
        break;
    case 32:
        if((value&~0xbbbbu) || (encoder(&next) && (value&0x88u)))return false;
        for(unsigned c=0;c<4;++c){const unsigned bits=(value>>(4*c))&15;
            if((bits&8) && (!input_mode(&next,c) || !(bits&2)))return false;
            if(!(bits&1) || ((next.ccer^value)&(1u<<(4*c))))next.capture_div[c]=0;
        }
        next.ccer=value;break;
    case 36:next.cnt=value&next.mask;
        if(centered(&next)){if(!next.cnt)next.cr1&=~DIR;else if(next.cnt==next.active_arr)next.cr1|=DIR;}
        break;
    case 40:next.psc=value&0xffffu;break;
    case 44:next.arr=value&next.mask;if(!(next.cr1&ARPE))next.active_arr=next.arr;break;
    case 52:case 56:case 60:case 64:{const unsigned c=(at-52)/4;if(!input_mode(&next,c)){next.ccr[c]=value&next.mask;if(!(channel_config(&next,c)&8))next.active_ccr[c]=next.ccr[c];}break;}
    default:if(value)return false;break;
    }
    if(lq_st_timer_uses_etr(&next)){if(!next.filter_valid[4])prime_input(&next,4);}else next.filter_valid[4]=false;
    refresh_ref(&next);if(next.trgo_overflow)return false;*t=next;return true;
}
bool lq_st_timer_irq(const LqStTimer *t){return t && !t->held_reset && (t->sr&t->dier&0x5f)!=0;}
LqStTimerOutput lq_st_timer_output(const LqStTimer *t,unsigned c){
    LqStTimerOutput out={false,false};if(!t || c>=4 || t->held_reset)return out;
    out.enabled=!input_mode(t,c) && (t->ccer&(1u<<(c*4)))!=0;out.high=t->oc_ref[c]^((t->ccer&(2u<<(c*4)))!=0);return out;
}
bool lq_st_timer_deadline(const LqStTimer *t,uint64_t *at){
    if(!t || !at)return false;
    const bool active=internal_counting(t);const uint64_t update_cycles=active?until_update(t):UINT64_MAX;uint64_t cycles=UINT64_MAX;
    if(active && (t->dier&1) && !(t->sr&1) && !(t->cr1&UDIS))cycles=update_cycles;
    const uint64_t master=master_need(t);if(master<cycles)cycles=master;
    const uint64_t etrNeed=filter_need(t,4);if(etrNeed<cycles)cycles=etrNeed;
    for(unsigned c=0;c<4;++c){
        if(input_mode(t,c)){const uint64_t need=filter_need(t,c);if(need<cycles)cycles=need;continue;}
        if(!active)continue;
        const unsigned m=mode(t,c);const bool output=(t->ccer&(1u<<(c*4))) && m!=0;
        const bool interrupt=(t->dier&~t->sr&(2u<<c))!=0;
        if(!output && !interrupt)continue;
        if(update_cycles<cycles)cycles=update_cycles;
        const uint64_t match=match_ticks(t,c)*((uint64_t)t->active_psc+1)-t->psc_count;
        if(match<cycles)cycles=match;
    }
    if(cycles==UINT64_MAX){*at=UINT64_MAX;return true;}
    return lq_tick_clock_deadline(&t->clock,cycles,at);
}

bool lq_st_timer_itr(LqStTimer *t,uint8_t valid,uint8_t levels,uint8_t pulses,uint64_t now){
    if(!t || ((valid|levels|pulses)&~15u) || (pulses&~valid))return false;
    LqStTimer next=*t;if(!lq_st_timer_advance(&next,now))return false;
    const uint8_t oldValid=next.itr_valid,oldLevel=next.itr_level;
    next.itr_valid=valid;next.itr_level=levels;
    const unsigned sms=slave_mode(&next),ts=(next.smcr>>4)&7;const uint8_t bit=(uint8_t)(1u<<ts);
    if(next.clocked && !next.held_reset && ts<4 && (valid&oldValid&bit)){
        const bool changed=((oldLevel^levels)&bit)!=0,rising=(pulses&bit) || (changed && (levels&bit));
        // TRC enters the capture mux after TI filtering/polarity. Its rising
        // trigger events still pass through ICxPSC and CCxE. Capture before a
        // slave reset; external-clock mode instead captures the counted edge.
        if(rising && sms!=7)for(unsigned c=0;c<4;++c)if(input_mode(&next,c)==3)capture_event(&next,c,now);
        if(sms==5){if(changed && (next.cr1&CEN))next.sr|=64;}
        else if(rising && sms>=4){next.sr|=64;
            if(sms==4)reinitialize(&next,true);
            else if(sms==6)next.cr1|=CEN;
            else if(sms==7 && !(next.smcr&ECE))count(&next,1);
        }
        if(rising && sms==7)for(unsigned c=0;c<4;++c)if(input_mode(&next,c)==3)capture_event(&next,c,now);
    }
    refresh_ref(&next);if(next.trgo_overflow)return false;*t=next;return true;
}
