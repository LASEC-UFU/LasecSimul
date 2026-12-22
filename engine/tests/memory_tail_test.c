/* Exact direct/alias tails: no exposed padding and no partial failed writes.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/memory.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){++failures;if(failures<8)fprintf(stderr,"line %d: %s\n",__LINE__,#x);}}while(0)
int main(void){
    unsigned char bytes[8192],saved[8192];
    for(unsigned tail=1;tail<=4096;++tail){
        LqMemory *m=lq_memory_create();CHECK(m);memset(bytes,0x5a,sizeof(bytes));
        const unsigned size=4096+tail;uint32_t value=0;
        CHECK(lq_memory_map_direct(m,0x20000000,size,bytes,3)==LQ_MEM_OK);
        CHECK(lq_memory_host(m,0x20000000,size,1)==bytes);
        CHECK(!lq_memory_host(m,0x20000000,size+1,1));
        CHECK(lq_memory_read(m,0x20000000+size-1,1,0,&value,NULL)==LQ_MEM_OK && value==0x5a);
        CHECK(lq_memory_read(m,0x20000000+size,1,0,&value,NULL)!=LQ_MEM_OK);
        memcpy(saved,bytes,sizeof(bytes));
        CHECK(lq_memory_write(m,0x20000000+size-1,0x1234,2,0,NULL)!=LQ_MEM_OK);
        CHECK(!memcmp(saved,bytes,sizeof(bytes)));
        CHECK(lq_memory_map_alias(m,0,size,0x20000000)==LQ_MEM_OK);
        CHECK(lq_memory_host(m,0,size,3)==bytes && !lq_memory_host(m,size,1,1));
        CHECK(lq_memory_write(m,size-1,0x17,1,0,NULL)==LQ_MEM_OK && bytes[size-1]==0x17);
        CHECK(lq_memory_map_alias(m,0x10000000,size+1,0x20000000)!=LQ_MEM_OK);
        CHECK(!lq_memory_host(m,0x10000000,1,1));
        CHECK(lq_memory_map_alias(m,0x30000000,4097,0x20000000)==LQ_MEM_OK);
        CHECK(lq_memory_host(m,0x30001000,1,1)==bytes+4096 && !lq_memory_host(m,0x30001001,1,1));
        CHECK(lq_memory_host(m,0x20001000,tail,1)==bytes+4096);
        lq_memory_destroy(m);
    }
    LqMemory *m=lq_memory_create();uint32_t value=0;
    CHECK(lq_memory_map_direct(m,0x1fffc000,8,bytes,1)==LQ_MEM_OK);
    CHECK(lq_memory_read(m,0x1fffc004,4,0,&value,NULL)==LQ_MEM_OK);
    CHECK(lq_memory_read(m,0x1fffc008,1,0,&value,NULL)!=LQ_MEM_OK);
    CHECK(lq_memory_write(m,0x1fffc000,0,1,0,NULL)==LQ_MEM_DENIED);
    CHECK(lq_memory_map_direct(m,0x1fffc000,4096,bytes,1)==LQ_MEM_CONFLICT);
    CHECK(lq_memory_map_direct(m,1,8,bytes,1)==LQ_MEM_ARGUMENT);
    CHECK(lq_memory_map_direct(m,0xfffff000,4097,bytes,1)==LQ_MEM_ARGUMENT);
    lq_memory_destroy(m);
    printf("memory tails: checks=%u failures=%u padding=denied aliases=bounded writes=atomic\n",checks,failures);
    return failures?1:0;
}
