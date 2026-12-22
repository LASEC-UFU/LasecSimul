/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_timer_link.h"
#include <string.h>
static bool valid(const LqStTimerLink *g){return g && g->count && g->count<=LQ_ST_TIMER_LINK_MAX && g->route_count<=LQ_ST_TIMER_LINK_ROUTES;}
static bool settle(LqStTimerLink *g){
    /* Each round collects every producer first, then publishes all ITRs.
     * Thus array order cannot serialize two coincident producer snapshots. */
    for(unsigned round=0;round<64;++round){
        bool changed=false,level[LQ_ST_TIMER_LINK_MAX];uint64_t pulses[LQ_ST_TIMER_LINK_MAX];
        for(unsigned i=0;i<g->count;++i){
            level[i]=lq_st_timer_trgo_level(&g->timer[i]);
            const uint64_t seq=g->timer[i].trgo_sequence;
            pulses[i]=seq>=g->sequence[i]?seq-g->sequence[i]:0;
            /* Kernel/event boundaries keep each observable source strobe
             * separate. Multiple same-time feedback strobes are not merged. */
            if(pulses[i]>1)return false;
            if(pulses[i] || level[i]!=g->level[i])changed=true;
            g->sequence[i]=seq;g->level[i]=level[i];
        }
        uint8_t masks[LQ_ST_TIMER_LINK_MAX]={0},levels[LQ_ST_TIMER_LINK_MAX]={0},events[LQ_ST_TIMER_LINK_MAX]={0};
        for(unsigned r=0;r<g->route_count;++r){const LqStTimerRoute *p=&g->route[r];const uint8_t bit=(uint8_t)(1u<<p->input);
            masks[p->target]|=bit;if(level[p->source])levels[p->target]|=bit;if(pulses[p->source])events[p->target]|=bit;}
        for(unsigned i=0;i<g->count;++i)if(!lq_st_timer_itr(&g->timer[i],masks[i],levels[i],events[i],g->now))return false;
        if(!changed)return true;
    }
    return false;
}
bool lq_st_timer_link_init(LqStTimerLink *g,unsigned count,const unsigned *bits,uint64_t origin,uint64_t num,uint64_t den){
    if(!g || !bits || !count || count>LQ_ST_TIMER_LINK_MAX)return false;
    LqStTimerLink next;memset(&next,0,sizeof(next));next.count=count;next.now=origin;
    for(unsigned i=0;i<count;++i)if(!lq_st_timer_init(&next.timer[i],bits[i],origin,num,den))return false;
    *g=next;return true;
}
bool lq_st_timer_link_route(LqStTimerLink *g,unsigned source,unsigned target,unsigned input){
    if(!valid(g) || source>=g->count || target>=g->count || source==target || input>3 || g->route_count==LQ_ST_TIMER_LINK_ROUTES)return false;
    for(unsigned i=0;i<g->route_count;++i)if(g->route[i].target==target && g->route[i].input==input)return false;
    LqStTimerLink next=*g;next.route[next.route_count++]=(LqStTimerRoute){(uint8_t)source,(uint8_t)target,(uint8_t)input};next.timer[source].trgo_observed=true;
    if(!settle(&next))return false;
    *g=next;return true;
}
bool lq_st_timer_link_deadline(const LqStTimerLink *g,uint64_t *at){
    if(!valid(g) || !at)return false;
    uint64_t earliest=UINT64_MAX;
    for(unsigned i=0;i<g->count;++i){uint64_t due;if(!lq_st_timer_deadline(&g->timer[i],&due))return false;if(due<earliest)earliest=due;}
    *at=earliest;return true;
}
static bool advance(LqStTimerLink *g,uint64_t now){
    if(now<g->now)return false;
    while(g->now<now){
        uint64_t at;if(!lq_st_timer_link_deadline(g,&at))return false;if(at>now)at=now;if(at<=g->now)return false;
        for(unsigned i=0;i<g->count;++i)if(!lq_st_timer_advance(&g->timer[i],at))return false;
        g->now=at;if(!settle(g))return false;
    }
    return true;
}
bool lq_st_timer_link_advance(LqStTimerLink *g,uint64_t now){
    if(!valid(g))return false;
    LqStTimerLink next=*g;if(!advance(&next,now))return false;*g=next;return true;
}
bool lq_st_timer_link_write(LqStTimerLink *g,unsigned slot,uint32_t reg,uint32_t value,uint64_t now){
    if(!valid(g) || slot>=g->count)return false;
    LqStTimerLink next=*g;if(!advance(&next,now) || !lq_st_timer_write(&next.timer[slot],reg,value,now) || !settle(&next))return false;*g=next;return true;
}
bool lq_st_timer_link_read(LqStTimerLink *g,unsigned slot,uint32_t reg,uint64_t now,uint32_t *out){
    if(!valid(g) || slot>=g->count || !out)return false;
    LqStTimerLink next=*g;uint32_t value;if(!advance(&next,now) || !lq_st_timer_read(&next.timer[slot],reg,now,&value) || !settle(&next))return false;*g=next;*out=value;return true;
}
bool lq_st_timer_link_inputs(LqStTimerLink *g,const uint8_t *masks,const uint8_t *levels,uint64_t now){
    if(!valid(g) || !masks || !levels)return false;
    LqStTimerLink next=*g;if(!advance(&next,now))return false;
    for(unsigned i=0;i<g->count;++i)if(!lq_st_timer_inputs(&next.timer[i],masks[i],levels[i],now))return false;
    if(!settle(&next))return false;
    *g=next;return true;
}
bool lq_st_timer_link_clock(LqStTimerLink *g,uint64_t now,uint64_t num,uint64_t den,uint32_t gates,uint32_t resets){
    if(!valid(g) || ((gates|resets)>>g->count))return false;
    LqStTimerLink next=*g;if(!advance(&next,now))return false;
    for(unsigned i=0;i<g->count;++i)if(!lq_st_timer_clock(&next.timer[i],now,num,den,(gates&(1u<<i))!=0,(resets&(1u<<i))!=0))return false;
    /* Metadata subscriptions survive register resets. */
    for(unsigned r=0;r<next.route_count;++r)next.timer[next.route[r].source].trgo_observed=true;
    if(!settle(&next))return false;
    *g=next;return true;
}
