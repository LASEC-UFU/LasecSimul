/* Own compiled C firmware runner; no CRT, peripherals or board claim.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768],ram[2560];
int main(int argc,char **argv){
    CHECK(argc==3);const LqAvrPrototypeProfile *p=lq_avr_prototype_profile(argv[1]);CHECK(p);
    memset(flash,0xff,sizeof(flash));FILE *f=fopen(argv[2],"rb");CHECK(f);const size_t bytes=fread(flash,1,sizeof(flash),f);CHECK(!ferror(f) && bytes>0 && bytes<sizeof(flash));fclose(f);
    unsigned runs=0;for(unsigned value=0;value<256;++value)for(unsigned quantum=1;quantum<=19;++quantum){
        memset(ram,0xa5,sizeof(ram));ram[1]=(uint8_t)value;LqAvrPrototype s={0};CHECK(!lq_avr_prototype_init(&s,argv[1],ram,p->sram_bytes,0));
        unsigned pending=0,turns=0;uint64_t cycles=0,instructions=0;LqAvrPrototypeRun out;
        do{pending+=quantum;out=lq_avr_prototype_run(&s,flash,sizeof(flash),pending);pending-=(unsigned)out.cycles;cycles+=out.cycles;instructions+=out.instructions;CHECK(++turns<5000);}while(!out.status);
        const unsigned n=value?value:256,expected=n*(n+1)/2;
        CHECK(out.status==-ENOTSUP && flash[2*s.pc]==0xff && flash[2*s.pc+1]==0xff && ram[0]==(uint8_t)expected);
        /* Emitted -Os loop: LDS, LDI, n*(ADD,SUBI,BRNE), STS. Last branch not taken. */
        CHECK(cycles==4*n+4 && instructions==3*n+3 && s.cycles==cycles && s.instructions==instructions && s.sp==p->ram_end);
        CHECK(ram[1]==value);for(unsigned i=2;i<p->sram_bytes;++i){CHECK(ram[i]==0xa5);}
        ++runs;
    }
    printf("AVR firmware: model=%s runs=%u inputs=256 budgetPartitions=19 C=runtimeSum cycles=independentCodeOracle\n",argv[1],runs);return 0;
}
