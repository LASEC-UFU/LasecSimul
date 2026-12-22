/* Request-driven DMA byte-stream conformance; no QEMU dependency.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_dma.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){if(failures<20)fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
typedef struct Bus {uint8_t memory[4096],input[256],output[256],levels[8];unsigned stream,channel,width,acks,bytes;bool error;} Bus;
static bool mem_read(void *p,uint32_t a,unsigned n,uint32_t *v,uint64_t at){
    Bus *b=p;(void)at;if(a% n || a>sizeof(b->memory)-n)return false;*v=0;for(unsigned i=0;i<n;++i)*v|=(uint32_t)b->memory[a+i]<<(8*i);return true;
}
static bool mem_write(void *p,uint32_t a,unsigned n,uint32_t v,uint64_t at){
    Bus *b=p;(void)at;if(a%n || a>sizeof(b->memory)-n)return false;for(unsigned i=0;i<n;++i)b->memory[a+i]=(uint8_t)(v>>(8*i));return true;
}
static bool per_read(void *p,unsigned s,unsigned c,uint32_t a,unsigned n,uint32_t *v,uint64_t at){
    Bus *b=p;(void)at;CHECK(s==b->stream && c==b->channel && a==0x40000000 && n==b->width);
    if(b->error)return false;
    CHECK(b->levels[s]&(1u<<c));*v=0;for(unsigned i=0;i<n;++i)*v|=(uint32_t)b->input[b->bytes+i]<<(8*i);
    b->bytes+=n;++b->acks;b->levels[s]=0;return true;
}
static bool per_write(void *p,unsigned s,unsigned c,uint32_t a,unsigned n,uint32_t v,uint64_t at){
    Bus *b=p;(void)at;CHECK(s==b->stream && c==b->channel && a==0x40000000 && n==b->width);
    if(b->error)return false;
    CHECK(b->levels[s]&(1u<<c));for(unsigned i=0;i<n;++i)b->output[b->bytes+i]=(uint8_t)(v>>(8*i));
    b->bytes+=n;++b->acks;b->levels[s]=0;return true;
}
static LqStDmaBus bus(Bus *b){const LqStDmaBus result={b,mem_read,mem_write,per_read,per_write};return result;}
static void fresh(LqStDma *d,Bus *b,unsigned controller,unsigned stream,unsigned width){
    memset(b,0,sizeof(*b));b->stream=stream;b->channel=4;b->width=width;
    for(unsigned i=0;i<256;++i)b->memory[i]=b->input[i]=(uint8_t)(i*29+7);
    CHECK(lq_st_dma_init(d,controller,0,1000000,1));CHECK(lq_st_dma_clock(d,0,1000000,1,true,false));
}
static unsigned offset(unsigned s,unsigned r){return 16+24*s+r;}
static void wr(LqStDma *d,unsigned s,unsigned r,unsigned v){CHECK(lq_st_dma_write(d,offset(s,r),v));}
static void start(LqStDma *d,Bus *b,unsigned cr,unsigned count,unsigned address,unsigned fifo){
    wr(d,b->stream,4,count);wr(d,b->stream,8,0x40000000);wr(d,b->stream,12,address);wr(d,b->stream,20,fifo);wr(d,b->stream,0,cr|(4u<<25)|1);
}
static void step(LqStDma *d,Bus *b,bool grant){
    uint64_t at;CHECK(lq_st_dma_deadline(d,&at));
    if(at==UINT64_MAX)at=d->clock.now_ns+500;
    CHECK(lq_st_dma_advance(d,at,bus(b)));
    if(grant)b->levels[b->stream]=(uint8_t)(1u<<b->channel);
    CHECK(lq_st_dma_requests(d,b->levels));
}
static void matrix(void){
    for(unsigned controller=1;controller<=2;++controller)for(unsigned stream=0;stream<8;++stream)
    for(unsigned p=0;p<3;++p)for(unsigned m=0;m<3;++m)for(unsigned fifo=0;fifo<5;++fifo)for(unsigned tx=0;tx<2;++tx){
        LqStDma d;Bus b;fresh(&d,&b,controller,stream,1u<<p);const unsigned width=fifo?m:p;
        start(&d,&b,(tx?64:0)|(1u<<10)|(p<<11)|(m<<13)|0x1c,16,tx?0:1024,fifo?4|(fifo-1):0);
        CHECK(((d.stream[stream].cr>>13)&3)==width);
        for(unsigned n=0;n<2000 && (d.stream[stream].cr&1);++n)step(&d,&b,b.acks<16 && n%3==0);
        if((d.stream[stream].cr&1) && failures<10)fprintf(stderr,"pending c=%u s=%u p=%u m=%u f=%u tx=%u count=%u loaded=%u stored=%u ndtr=%u refill=%u acks=%u\n",controller,stream,p,m,fifo,tx,d.stream[stream].count,d.stream[stream].loaded,d.stream[stream].stored,d.stream[stream].ndtr,d.stream[stream].draining,b.acks);
        CHECK(!(d.stream[stream].cr&1) && !d.stream[stream].ndtr && d.stream[stream].flags==48 && b.acks==16);
        CHECK(!memcmp(tx?b.output:b.memory+1024,b.input,16*b.width));CHECK(lq_st_dma_irq(&d,stream));
    }
}
static void request_and_errors(void){
    LqStDma d,saved;Bus b;fresh(&d,&b,1,5,1);start(&d,&b,64|1024,4,0,0);
    step(&d,&b,false); // direct TX prefetch without a peripheral request
    uint64_t due;CHECK(lq_st_dma_deadline(&d,&due) && due==UINT64_MAX && b.acks==0 && d.stream[5].count==1);
    b.levels[5]=8;CHECK(lq_st_dma_requests(&d,b.levels));CHECK(lq_st_dma_deadline(&d,&due) && due==UINT64_MAX);
    CHECK(lq_st_dma_advance(&d,12345,bus(&b)));b.levels[5]=16;CHECK(lq_st_dma_requests(&d,b.levels));
    CHECK(lq_st_dma_deadline(&d,&due) && due==13000);saved=d;CHECK(!lq_st_dma_advance(&d,13001,bus(&b)) && !memcmp(&d,&saved,sizeof(d)));
    CHECK(lq_st_dma_clock(&d,12345,1000000,1,false,false));CHECK(lq_st_dma_advance(&d,20000,bus(&b)) && !b.acks);
    CHECK(lq_st_dma_clock(&d,20000,1000000,1,true,false));step(&d,&b,false);CHECK(b.acks==1 && d.stream[5].ndtr==3);
    b.error=true;for(unsigned n=0;n<10 && (d.stream[5].cr&1);++n)step(&d,&b,true);CHECK(d.stream[5].flags==8 && b.acks==1);
    // Stop TX discards prefetched bytes and does not await a new request.
    fresh(&d,&b,1,6,1);start(&d,&b,64|1024,8,0,7);for(unsigned n=0;n<4;++n)step(&d,&b,false);
    wr(&d,6,0,d.stream[6].cr&~1u);step(&d,&b,false);CHECK(!(d.stream[6].cr&1) && d.stream[6].flags==32 && !b.acks);
}
static void buffers(void){
    for(unsigned dbm=0;dbm<2;++dbm){LqStDma d;Bus b;fresh(&d,&b,1,1,1);
        wr(&d,1,16,1280);start(&d,&b,1024|(1u<<8)|(dbm?(1u<<18):0),4,1024,0);
        unsigned rounds=0;
        for(unsigned n=0;n<1000 && rounds<3;++n){step(&d,&b,b.acks<(rounds+1)*4);
            if(d.stream[1].flags&32){++rounds;CHECK(d.stream[1].ndtr==4 && (d.stream[1].cr&1));
                if(dbm){CHECK(((d.stream[1].cr>>19)&1)==(rounds%2));if(rounds==1)wr(&d,1,12,1536);}
                CHECK(lq_st_dma_write(&d,8,0x30u<<6));
            }
        }CHECK(rounds==3 && b.acks==12);
        if(dbm){CHECK(!memcmp(b.memory+1024,b.input,4) && !memcmp(b.memory+1280,b.input+4,4) && !memcmp(b.memory+1536,b.input+8,4));}
        else CHECK(!memcmp(b.memory+1024,b.input+8,4));
        wr(&d,1,0,d.stream[1].cr&~1u);step(&d,&b,false);CHECK(!(d.stream[1].cr&1));
    }
    LqStDma d;Bus b;fresh(&d,&b,2,0,1);start(&d,&b,1024|(1u<<18),4,1024,0);
    wr(&d,0,12,2048);CHECK(d.stream[0].flags==8 && !(d.stream[0].cr&1)); // active target write is hardware TE
}
int main(void){matrix();request_and_errors();buffers();printf("STM32 peripheral DMA: checks=%u failures=%u request=level direct=1 fifo=1 packing=1 circular=1 doubleBuffer=1 gate=1 stop=1\n",checks,failures);return failures?1:0;}
