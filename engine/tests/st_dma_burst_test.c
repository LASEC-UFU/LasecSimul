/* Burst data/priority conformance with independent grant-order expectations.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_dma.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){if(failures<20)fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
typedef struct Bus {uint8_t memory[8192],levels[8],output[256];unsigned reads,writes,acks,nr,nw;uint32_t read_log[1024],write_log[1024],bad_read,bad_write;bool increment;} Bus;
static bool read_memory(void *p,uint32_t a,unsigned size,uint32_t *v,uint64_t at){
    Bus *b=p;(void)at;if(a==b->bad_read || a%size || a>sizeof(b->memory)-size)return false;
    *v=0;for(unsigned i=0;i<size;++i)*v|=(uint32_t)b->memory[a+i]<<(8*i);
    if(b->nr<1024)b->read_log[b->nr++]=a;
    ++b->reads;return true;
}
static bool write_memory(void *p,uint32_t a,unsigned size,uint32_t v,uint64_t at){
    Bus *b=p;(void)at;if(a==b->bad_write || a%size || a>sizeof(b->memory)-size)return false;
    for(unsigned i=0;i<size;++i)b->memory[a+i]=(uint8_t)(v>>(8*i));
    if(b->nw<1024)b->write_log[b->nw++]=a;
    ++b->writes;return true;
}
static bool read_peripheral(void *p,unsigned stream,unsigned channel,uint32_t a,unsigned size,uint32_t *v,uint64_t at){
    Bus *b=p;(void)at;CHECK(stream==1 && channel==4 && size==1 && a==0x40000000+(b->increment?b->acks:0));
    *v=0x80+b->acks++;b->levels[1]=0;return true;
}
static bool write_peripheral(void *p,unsigned stream,unsigned channel,uint32_t a,unsigned size,uint32_t v,uint64_t at){
    Bus *b=p;(void)at;CHECK(stream==1 && channel==4 && size==1 && a==0x40000000);
    if(b->acks<256)b->output[b->acks]=(uint8_t)v;
    ++b->acks;b->levels[1]=0;return true;
}
static LqStDmaBus bus(Bus *b){const LqStDmaBus result={b,read_memory,write_memory,read_peripheral,write_peripheral};return result;}
static void fresh(LqStDma *d,Bus *b){
    memset(b,0,sizeof(*b));b->bad_read=b->bad_write=UINT32_MAX;
    for(unsigned i=0;i<1024;++i)b->memory[i]=(uint8_t)(i*19+3);
    CHECK(lq_st_dma_init(d,2,0,1000000,1));CHECK(lq_st_dma_clock(d,0,1000000,1,true,false));
}
static unsigned offset(unsigned s,unsigned r){return 16+s*24+r;}
static void wr(LqStDma *d,unsigned s,unsigned r,unsigned v){CHECK(lq_st_dma_write(d,offset(s,r),v));}
static unsigned length(unsigned code){return code?2u<<code:1;}
static void configure(LqStDma *d,unsigned s,unsigned cr,unsigned count,unsigned from,unsigned to,unsigned fcr){
    wr(d,s,4,count);wr(d,s,8,from);wr(d,s,12,to);wr(d,s,20,fcr);wr(d,s,0,cr|1);
}
static void step(LqStDma *d,Bus *b){uint64_t at;CHECK(lq_st_dma_deadline(d,&at) && at!=UINT64_MAX);if(at!=UINT64_MAX)CHECK(lq_st_dma_advance(d,at,bus(b)));CHECK(lq_st_dma_requests(d,b->levels));}
static void finish(LqStDma *d,Bus *b){for(unsigned i=0;i<2000;++i){uint64_t at;CHECK(lq_st_dma_deadline(d,&at));if(at==UINT64_MAX)return;step(d,b);}
    if(failures<3)for(unsigned i=0;i<8;++i)if(d->stream[i].cr&1)fprintf(stderr,"pending stream=%u cr=%x count=%u ndtr=%u drain=%u loaded=%u stored=%u locks=%u,%u\n",i,d->stream[i].cr,d->stream[i].count,d->stream[i].ndtr,d->stream[i].draining,d->stream[i].loaded,d->stream[i].stored,d->port[0].remaining,d->port[1].remaining);
    CHECK(false);}
static void matrix(void){
    for(unsigned s=0;s<8;++s)for(unsigned p=0;p<3;++p)for(unsigned m=0;m<3;++m)
    for(unsigned pb=0;pb<4;++pb)for(unsigned mb=0;mb<4;++mb)for(unsigned f=0;f<4;++f){
        LqStDma d;Bus b;fresh(&d,&b);const unsigned ps=1u<<p,ms=1u<<m,bytes=16*ps,threshold=4*(f+1),pbytes=length(pb)*ps,mbytes=length(mb)*ms;
        const bool valid=pbytes<=16 && mbytes<=16 && (!mb || threshold%mbytes==0) && !(pb && pbytes==16 && threshold==12);
        configure(&d,s,0x69c|(p<<11)|(m<<13)|(pb<<21)|(mb<<23),16,0,4096,0x84|f);
        if(!valid){CHECK(!(d.stream[s].cr&1) && d.stream[s].flags==1 && lq_st_dma_irq(&d,s));CHECK(!b.reads && !b.writes);continue;}
        finish(&d,&b);CHECK(!memcmp(b.memory,b.memory+4096,bytes));CHECK(b.reads==16 && b.writes==bytes/ms && d.stream[s].flags==48 && !(d.stream[s].cr&1));
    }
}
static void priority(void){
    LqStDma d;Bus b;fresh(&d,&b);const unsigned cr=0x69c|(3u<<21)|(3u<<23);
    configure(&d,0,cr,32,0,4096,7);step(&d,&b);CHECK(d.port[1].remaining==15);
    configure(&d,1,cr|(3u<<16),16,512,6144,7);finish(&d,&b);
    CHECK(b.nr==48 && b.nw==48);
    for(unsigned i=0;i<48;++i){const unsigned block=i/16,within=i%16;
        CHECK(b.read_log[i]==(block==0?0:block==1?512:16)+within);
        CHECK(b.write_log[i]==(block==0?4096:block==1?6144:4112)+within);
    }
    CHECK(!memcmp(b.memory,b.memory+4096,32) && !memcmp(b.memory+512,b.memory+6144,16));
    // A ready high-priority destination cannot preempt an existing memory burst.
    fresh(&d,&b);configure(&d,0,cr,16,0,4096,7);for(unsigned i=0;i<17;++i)step(&d,&b);
    CHECK(d.port[0].remaining==15 && b.writes==1);
    b.increment=true;
    configure(&d,1,(4u<<25)|(3u<<16)|(1u<<21)|(1u<<23)|0x61c,4,0x40000000,6144,4);
    b.levels[1]=16;CHECK(lq_st_dma_requests(&d,b.levels));finish(&d,&b);
    CHECK(b.acks==4 && b.nw==20);for(unsigned i=0;i<20;++i)CHECK(b.write_log[i]==(i<16?4096+i:6144+i-16));
    for(unsigned i=0;i<4;++i)CHECK(b.memory[6144+i]==0x80+i);
}
static void peripheral_memory_bursts(void){
    for(unsigned controller=1;controller<=2;++controller)for(unsigned tx=0;tx<2;++tx)for(unsigned mb=1;mb<4;++mb){
        LqStDma d;Bus b;fresh(&d,&b);d.controller=controller;
        configure(&d,1,(4u<<25)|(mb<<23)|0x41c|(tx?64:0),64,0x40000000,tx?0:6144,7);
        unsigned sleeps=0;
        for(unsigned n=0;n<6000 && (d.stream[1].cr&1);++n){uint64_t at;CHECK(lq_st_dma_deadline(&d,&at));
            if(at==UINT64_MAX){++sleeps;at=d.clock.now_ns+500;}
            CHECK(lq_st_dma_advance(&d,at,bus(&b)));
            if(b.acks<64 && n%7==0)b.levels[1]=16;
            CHECK(lq_st_dma_requests(&d,b.levels));
        }
        CHECK(!(d.stream[1].cr&1) && b.acks==64 && sleeps && d.stream[1].flags==48);
        for(unsigned i=0;i<64;++i)CHECK(tx?b.output[i]==b.memory[i]:b.memory[6144+i]==0x80+i);
    }
}
static void tails(void){
    for(unsigned p=0;p<3;++p)for(unsigned m=0;m<3;++m)for(unsigned pb=0;pb<4;++pb)for(unsigned mb=0;mb<4;++mb)
    for(unsigned f=0;f<4;++f)for(unsigned count=1;count<32;++count){
        const unsigned ps=1u<<p,ms=1u<<m,bytes=count*ps,threshold=4*(f+1),pbytes=length(pb)*ps,mbytes=length(mb)*ms;
        if(bytes%ms || pbytes>16 || mbytes>16 || (mb && threshold%mbytes) || (pb && pbytes==16 && threshold==12))continue;
        LqStDma d;Bus b;fresh(&d,&b);configure(&d,0,0x69c|(p<<11)|(m<<13)|(pb<<21)|(mb<<23),count,0,4096,4|f);
        finish(&d,&b);CHECK(b.reads==count && b.writes==bytes/ms && !memcmp(b.memory,b.memory+4096,bytes));
    }
}
static void lifecycle(void){
    LqStDma d;Bus b;const unsigned cr=0x69c|(3u<<21)|(3u<<23);
    fresh(&d,&b);configure(&d,0,cr,32,0,4096,7);for(unsigned i=0;i<3;++i)step(&d,&b);
    wr(&d,0,0,d.stream[0].cr&~1u);finish(&d,&b);CHECK(b.reads==16 && b.writes==16 && d.stream[0].ndtr==16 && d.stream[0].flags==48);
    // TX stop completes the committed memory prefetch, then discards it.
    fresh(&d,&b);configure(&d,0,0x45c|(3u<<23),32,0x40000000,0,7);for(unsigned i=0;i<3;++i)step(&d,&b);
    wr(&d,0,0,d.stream[0].cr&~1u);finish(&d,&b);CHECK(b.reads==16 && !b.acks && d.stream[0].ndtr==32 && d.stream[0].flags==32);
    fresh(&d,&b);configure(&d,0,cr,32,0,4096,7);step(&d,&b);step(&d,&b);
    CHECK(lq_st_dma_clock(&d,2500,1000000,1,false,false));CHECK(lq_st_dma_advance(&d,20000,bus(&b)) && b.reads==2 && d.port[1].remaining==14);
    CHECK(lq_st_dma_clock(&d,20000,2000000,1,true,false));step(&d,&b);CHECK(d.clock.now_ns==20500 && b.reads==3 && d.port[1].remaining==13);
    CHECK(lq_st_dma_clock(&d,20750,2000000,1,true,true));CHECK(!d.port[0].remaining && !d.port[1].remaining);CHECK(lq_st_dma_advance(&d,1000000,bus(&b)) && b.reads==3 && !b.writes);
    fresh(&d,&b);configure(&d,0,cr,32,0,4096,7);b.bad_read=5;finish(&d,&b);CHECK(d.stream[0].flags==8 && !d.port[1].remaining && b.reads==5);
    configure(&d,1,cr,16,512,6144,7);finish(&d,&b);CHECK(!memcmp(b.memory+512,b.memory+6144,16));
}
static void repeating(void){
    for(unsigned tx=0;tx<2;++tx)for(unsigned dbm=0;dbm<2;++dbm){LqStDma d;Bus b;fresh(&d,&b);
        wr(&d,1,16,tx?32:6160);
        configure(&d,1,(4u<<25)|(1u<<23)|0x41c|(tx?64:0)|(dbm?(1u<<18):(1u<<8)),8,0x40000000,tx?0:6144,4);
        unsigned rounds=0;
        for(unsigned n=0;n<1000 && rounds<2;++n){uint64_t at;CHECK(lq_st_dma_deadline(&d,&at));if(at==UINT64_MAX)at=d.clock.now_ns+500;
            CHECK(lq_st_dma_advance(&d,at,bus(&b)));if(b.acks<16)b.levels[1]=16;CHECK(lq_st_dma_requests(&d,b.levels));
            if(d.stream[1].flags&32){++rounds;CHECK(d.stream[1].ndtr==8 && (d.stream[1].cr&1));CHECK(lq_st_dma_write(&d,8,0x30u<<6));}
        }
        CHECK(rounds==2 && b.acks==16 && ((d.stream[1].cr>>19)&1)==0);
        for(unsigned i=0;i<16;++i){if(tx)CHECK(b.output[i]==b.memory[(i>=8 && dbm?32:0)+i%8]);
            else if(dbm)CHECK(b.memory[(i<8?6144:6160)+i%8]==0x80+i);
            else if(i>=8)CHECK(b.memory[6144+i%8]==0x80+i);
        }
        wr(&d,1,0,d.stream[1].cr&~31u);finish(&d,&b);CHECK(!(d.stream[1].cr&1));
    }
    LqStDma d,saved;Bus b;fresh(&d,&b);wr(&d,1,4,3);wr(&d,1,20,4);saved=d;
    CHECK(!lq_st_dma_write(&d,offset(1,0),(4u<<25)|(1u<<23)|0x51d) && !memcmp(&d,&saved,sizeof(d))); // circular count not a burst multiple
}
static void domains_and_tails(void){
    LqStDma d,saved;Bus b;const unsigned cr=0x69c|(3u<<21)|(3u<<23);
    fresh(&d,&b);configure(&d,0,cr,16,1018,4096,7);saved=d;CHECK(!lq_st_dma_advance(&d,1000,bus(&b)) && !memcmp(&d,&saved,sizeof(d)) && !b.reads && !b.writes);
    fresh(&d,&b);configure(&d,0,cr,16,0,4088,7);for(unsigned i=0;i<16;++i)step(&d,&b);saved=d;CHECK(!lq_st_dma_advance(&d,17000,bus(&b)) && !memcmp(&d,&saved,sizeof(d)) && !b.writes);
    fresh(&d,&b);configure(&d,0,cr,20,0,4096,7);finish(&d,&b);CHECK(b.reads==20 && b.writes==20 && !memcmp(b.memory,b.memory+4096,20));
    fresh(&d,&b);configure(&d,0,cr,3,1022,4096,7);finish(&d,&b);CHECK(b.reads==3 && b.writes==3 && !memcmp(b.memory+1022,b.memory+4096,3));
    fresh(&d,&b);wr(&d,0,4,4);wr(&d,0,20,7);saved=d;
    CHECK(!lq_st_dma_write(&d,offset(0,0),(cr&~(1u<<10))|1) && !memcmp(&d,&saved,sizeof(d)));
    // Direct mode ignores burst fields, including otherwise invalid sizes.
    fresh(&d,&b);configure(&d,0,0x45c|(3u<<21)|(3u<<23)|(2u<<11)|(1u<<15),4,0x40000000,0,0);
    CHECK(!(d.stream[0].cr&((15u<<21)|(1u<<15))) && ((d.stream[0].cr>>13)&3)==2);
}
int main(void){matrix();tails();priority();peripheral_memory_bursts();repeating();lifecycle();domains_and_tails();printf("STM32 DMA bursts: checks=%u failures=%u FIFO=matrix priority=atomic ports=independent stop=committed gate=preserved reset=cleared tail=single domain=refused\n",checks,failures);return failures?1:0;}
