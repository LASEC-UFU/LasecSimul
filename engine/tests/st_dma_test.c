/* DMA register/FIFO conformance with independent byte-stream expectations.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_dma.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){if(failures<20)fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
typedef struct Bus {uint8_t memory[4096];unsigned reads,writes;uint32_t bad_read,bad_write;uint64_t last;unsigned log[1024],used;} Bus;
static bool read_bus(void *opaque,uint32_t address,unsigned size,uint32_t *value,uint64_t at){
    Bus *b=opaque;CHECK(at>=b->last);b->last=at;
    if(address==b->bad_read || address%size || address>sizeof(b->memory)-size)return false;
    *value=0;for(unsigned i=0;i<size;++i)*value|=(uint32_t)b->memory[address+i]<<(8*i);
    ++b->reads;if(b->used<1024)b->log[b->used++]=address;return true;
}
static bool write_bus(void *opaque,uint32_t address,unsigned size,uint32_t value,uint64_t at){
    Bus *b=opaque;CHECK(at>=b->last);b->last=at;
    if(address==b->bad_write || address%size || address>sizeof(b->memory)-size)return false;
    for(unsigned i=0;i<size;++i)b->memory[address+i]=(uint8_t)(value>>(8*i));
    ++b->writes;if(b->used<1024)b->log[b->used++]=address|0x10000;return true;
}
static LqStDmaBus bus(Bus *b){const LqStDmaBus x={b,read_bus,write_bus,NULL,NULL};return x;}
static void fresh(LqStDma *d,Bus *b){
    memset(b,0,sizeof(*b));b->bad_read=b->bad_write=UINT32_MAX;
    for(unsigned i=0;i<1024;++i)b->memory[i]=(uint8_t)(i*37+11);
    CHECK(lq_st_dma_init(d,2,0,1000000,1));CHECK(lq_st_dma_clock(d,0,1000000,1,true,false));
}
static unsigned reg(unsigned s,unsigned r){return 16+s*24+r;}
static void wr(LqStDma *d,unsigned s,unsigned r,uint32_t v){CHECK(lq_st_dma_write(d,reg(s,r),v));}
static uint32_t rd(LqStDma *d,unsigned offset){uint32_t v=0;CHECK(lq_st_dma_read(d,offset,&v));return v;}
static uint64_t tick(LqStDma *d,Bus *b){uint64_t at=0;CHECK(lq_st_dma_deadline(d,&at));CHECK(at!=UINT64_MAX);if(at!=UINT64_MAX)CHECK(lq_st_dma_advance(d,at,bus(b)));return at;}
static void finish(LqStDma *d,Bus *b){for(unsigned n=0;n<2000;++n){uint64_t at;CHECK(lq_st_dma_deadline(d,&at));if(at==UINT64_MAX)return;tick(d,b);}CHECK(false);}
static void start(LqStDma *d,unsigned s,unsigned cr,unsigned count,unsigned from,unsigned to,unsigned fcr){
    wr(d,s,4,count);wr(d,s,8,from);wr(d,s,12,to);wr(d,s,20,fcr);wr(d,s,0,cr|0x81);
}
static void matrix(void){
    for(unsigned stream=0;stream<8;++stream)for(unsigned p=0;p<3;++p)for(unsigned m=0;m<3;++m)
    for(unsigned f=0;f<4;++f)for(unsigned increments=0;increments<4;++increments)for(unsigned pincos=0;pincos<2;++pincos){
        LqStDma d;Bus b;fresh(&d,&b);uint8_t expected[64]={0},packed[64]={0};
        const unsigned ps=1u<<p,ms=1u<<m,count=16,bytes=count*ps,cr=(p<<11)|(m<<13)|(increments<<9)|(pincos<<15)|0x1c;
        for(unsigned i=0;i<count;++i)for(unsigned j=0;j<ps;++j)packed[i*ps+j]=b.memory[(increments&1?i*(pincos?4:ps):0)+j];
        for(unsigned i=0;i<bytes/ms;++i)memcpy(expected+((increments&2)?i*ms:0),packed+i*ms,ms);
        start(&d,stream,cr,count,0,2048,4|f);const uint32_t programmed=d.stream[stream].cr;
        CHECK(rd(&d,reg(stream,20))==(0x24u|f));
        finish(&d,&b);CHECK(!memcmp(b.memory+2048,expected,sizeof(expected)));
        CHECK(b.reads==count && b.writes==bytes/ms && d.stream[stream].ndtr==0);
        CHECK(d.stream[stream].cr==(programmed&~1u) && lq_st_dma_irq(&d,stream));
        const unsigned shift=(unsigned[]){0,6,16,22}[stream%4];
        CHECK(rd(&d,stream<4?0:4)==(0x30u<<shift));
        CHECK(lq_st_dma_write(&d,stream<4?8:12,0x30u<<shift));CHECK(!lq_st_dma_irq(&d,stream));
        CHECK(rd(&d,reg(stream,8))==0 && rd(&d,reg(stream,12))==2048);
        // Re-enable reloads NDTR and base pointers, not old internal cursors.
        CHECK(lq_st_dma_write(&d,reg(stream,0),programmed));finish(&d,&b);CHECK(b.reads==count*2);
    }
}
static void arbitration(void){
    LqStDma d;Bus b;fresh(&d,&b);
    for(unsigned s=0;s<8;++s)start(&d,s,0x600|((s==7?3:s==4?2:0)<<16),4,s*64,2048+s*64,4);
    finish(&d,&b);
    // Source grant order: PL descends, then lower stream number. Each byte
    // transfer fills a 4-byte threshold before that stream switches to drain.
    unsigned at=0;const unsigned order[]={7,4,0,1,2,3,5,6};
    for(unsigned i=0;i<b.used;++i)if(!(b.log[i]&0x10000)){CHECK(b.log[i]==order[at/4]*64+at%4);++at;}
    CHECK(at==32 && b.writes==32);
    for(unsigned s=0;s<8;++s)CHECK(!memcmp(b.memory+s*64,b.memory+2048+s*64,4));
    // Both ports really overlap: read of stream4 and write of stream7 same tick.
    CHECK(d.clock.now_ns<64000);
}
static void flags_stop_errors(void){
    LqStDma d,saved;Bus b;fresh(&d,&b);start(&d,0,0x600|0x1c,8,0,2048,4);
    for(unsigned i=0;i<6;++i)tick(&d,&b); // four loads and two stores
    CHECK(!(d.stream[0].flags&16));tick(&d,&b);tick(&d,&b);CHECK(d.stream[0].flags&16);
    CHECK(lq_st_dma_write(&d,8,16));finish(&d,&b);CHECK(d.stream[0].flags==32); // HT must not relatch
    fresh(&d,&b);start(&d,0,0x600|0x1c,20,0,2048,7);
    tick(&d,&b);tick(&d,&b);CHECK(b.writes==0 && d.stream[0].ndtr==18);
    wr(&d,0,0,d.stream[0].cr&~1u);CHECK(d.stream[0].cr&1);finish(&d,&b);
    CHECK(b.reads==2 && b.writes==2 && d.stream[0].ndtr==18 && d.stream[0].flags==32);
    fresh(&d,&b);start(&d,0,0x600|0x1c,8,0,2048,4);b.bad_read=2;finish(&d,&b);
    CHECK(d.stream[0].flags==8 && !b.writes && d.stream[0].ndtr==6 && lq_st_dma_irq(&d,0));
    fresh(&d,&b);start(&d,0,0x600|0x1c,8,0,2048,4);b.bad_write=2049;finish(&d,&b);
    CHECK(d.stream[0].flags==8 && b.writes==1 && b.memory[2049]==0);
    fresh(&d,&b);start(&d,0,0x600|0x1c,8,0,2048,4);saved=d;
    CHECK(!lq_st_dma_write(&d,reg(0,4),99) && !memcmp(&d,&saved,sizeof(d)));
    CHECK(!lq_st_dma_write(&d,reg(0,0),d.stream[0].cr^(1u<<16)) && !memcmp(&d,&saved,sizeof(d)));
    CHECK(!lq_st_dma_advance(&d,1001,bus(&b)) && !memcmp(&d,&saved,sizeof(d)) && !b.reads);
    CHECK(!lq_st_dma_clock(&d,1000,2000000,1,true,false) && !memcmp(&d,&saved,sizeof(d)));
}
static void clock_and_refusals(void){
    LqStDma d,saved;Bus b;fresh(&d,&b);start(&d,0,0x600,8,0,2048,4);
    CHECK(lq_st_dma_advance(&d,250,bus(&b)));CHECK(lq_st_dma_clock(&d,250,2000000,1,true,false));
    CHECK(tick(&d,&b)==625);CHECK(lq_st_dma_clock(&d,750,2000000,1,false,false));
    CHECK(lq_st_dma_advance(&d,1200,bus(&b)));CHECK(lq_st_dma_clock(&d,1200,2000000,1,true,false));
    CHECK(tick(&d,&b)==1625);CHECK(b.reads==2); // oscillator phase survives gating
    CHECK(lq_st_dma_clock(&d,1700,2000000,1,true,true));CHECK(!lq_st_dma_irq(&d,0));
    CHECK(lq_st_dma_advance(&d,9000,bus(&b)));CHECK(b.reads==2);
    CHECK(lq_st_dma_clock(&d,9000,2000000,1,true,false));CHECK(rd(&d,reg(0,20))==0x21);
    for(unsigned bit=0;bit<32;++bit){fresh(&d,&b);saved=d;
        if(bit==0 || bit==5 || bit==6 || bit==7 || bit==8 || bit==11 || bit==12 || bit==13 || bit==14 || bit==9 || bit==10 || bit==15 || (bit>=16 && bit<=19) || (bit>=21 && bit<=27) || (bit>=1 && bit<=4))continue;
        CHECK(!lq_st_dma_write(&d,reg(0,0),1u<<bit) && !memcmp(&d,&saved,sizeof(d)));
    }
    fresh(&d,&b);wr(&d,0,4,3);wr(&d,0,20,4);saved=d;
    CHECK(!lq_st_dma_write(&d,reg(0,0),0x81|(2u<<13)) && !memcmp(&d,&saved,sizeof(d))); // incomplete packed tail
    CHECK(!lq_st_dma_write(&d,reg(0,0),0x181) && !memcmp(&d,&saved,sizeof(d))); // circular
    CHECK(!lq_st_dma_write(&d,reg(0,0),0xc1) && !memcmp(&d,&saved,sizeof(d))); // reserved direction
    CHECK(!lq_st_dma_write(&d,reg(0,0),0x61) && !memcmp(&d,&saved,sizeof(d))); // peripheral flow control pending
    d.controller=1;saved=d;CHECK(!lq_st_dma_write(&d,reg(0,0),0x81) && !memcmp(&d,&saved,sizeof(d)));
    fresh(&d,&b);wr(&d,0,4,1);wr(&d,0,0,0xa1); // M2M forces FIFO and DMA flow control
    CHECK((d.stream[0].fcr&4) && !(d.stream[0].cr&32));finish(&d,&b);CHECK(b.reads==1 && b.writes==1 && d.stream[0].flags==32);
    fresh(&d,&b);start(&d,0,0,0,0,2048,4);uint64_t at;CHECK(lq_st_dma_deadline(&d,&at) && at==UINT64_MAX);
    wr(&d,0,0,d.stream[0].cr&~1u);finish(&d,&b);CHECK(d.stream[0].flags==32 && !b.reads && !b.writes);
}
static void hal_flag_masks(void){
    static const unsigned shifts[4]={0,6,16,22};
    LqStDma d,saved;Bus b;
    for(unsigned stream=0;stream<8;++stream)for(unsigned mask=0;mask<64;++mask){
        fresh(&d,&b);for(unsigned i=0;i<8;++i)d.stream[i].flags=0x3d;
        CHECK(lq_st_dma_write(&d,stream<4?8:12,mask<<shifts[stream%4]));
        for(unsigned i=0;i<8;++i)CHECK(d.stream[i].flags==(i==stream?(0x3du&~mask):0x3d));
    }
    for(unsigned bit=0;bit<32;++bit)if((bit>=12 && bit<16) || bit>=28){
        fresh(&d,&b);saved=d;CHECK(!lq_st_dma_write(&d,8,1u<<bit) && !memcmp(&d,&saved,sizeof(d)));
        CHECK(!lq_st_dma_write(&d,12,1u<<bit) && !memcmp(&d,&saved,sizeof(d)));
    }
}
int main(void){matrix();arbitration();flags_stop_errors();clock_and_refusals();hal_flag_masks();printf("STM32 DMA: %u checks, %u failures; nominal M2M FIFO/packing/arbitration/IRQ/clock/stop\n",checks,failures);return failures?1:0;}
