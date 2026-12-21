/* Descriptor CPU plans own their data and never guess missing topology.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/chip_cpu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned checks;
#define CHECK(x) do { if (!(x)) {fprintf(stderr,"chip CPU line %d: %s\n",__LINE__,#x);exit(1);}++checks; } while(0)
static void test(const char *path,unsigned version)
{
    FILE *file=fopen(path,"rb");CHECK(file);
    CHECK(!fseek(file,0,SEEK_END));long n=ftell(file);CHECK(n>0);rewind(file);
    size_t size=(size_t)n;uint8_t *image=malloc(size),*bad=malloc(size);CHECK(image && bad);
    CHECK(fread(image,1,size,file)==size);fclose(file);
    LqChipCpuConfig config,sentinel;memset(&sentinel,0xa5,sizeof(sentinel));
    CHECK(lq_chip_cpu_config(image,size,&config));
    CHECK(!strcmp(config.model,"cortex-m4f") && !strcmp(config.architecture,"armv7em"));
    CHECK(config.format==version && config.reset_hz==16000000 && config.external_irqs==96);
    CHECK(config.priority_bits==(version==3 ? 4u : 0u));
    for(size_t i=0;i<size;++i) {
        LqChipCpuConfig out=sentinel;
        CHECK(!lq_chip_cpu_config(image,i,&out) && !memcmp(&out,&sentinel,sizeof(out)));
    }
    memcpy(bad,image,size);bad[0]^=1;LqChipCpuConfig out=sentinel;
    CHECK(!lq_chip_cpu_config(bad,size,&out) && !memcmp(&out,&sentinel,sizeof(out)));
    if(version==3) {
        LqChipView view;CHECK(lq_chip_open(&view,image,size));
        memcpy(bad,image,size);size_t cpu=(size_t)(lq_chip_record(&view,LQ_CHIP_CPU,0)-image);
        bad[cpu+16]=9;CHECK(!lq_chip_cpu_config(bad,size,&out) && !memcmp(&out,&sentinel,sizeof(out)));
        memcpy(bad,image,size);bad[cpu+16]=0;CHECK(lq_chip_cpu_config(bad,size,&out) && !out.priority_bits);
    }
    memset(image,0,size);
    CHECK(!strcmp(config.model,"cortex-m4f") && !strcmp(config.architecture,"armv7em") && config.reset_hz==16000000);
    free(image);free(bad);
}
int main(int argc,char **argv)
{
    if(argc!=4) return 2;
    for(unsigned i=1;i<4;++i) test(argv[i],i);
    printf("chip CPU: checks=%u formats=3 owned=1\n",checks);return 0;
}
