/* Board-free graph fixture. SPDX-License-Identifier: GPL-3.0-or-later */
#include "qapi/error.h"
#include "qemu/module.h"
#include "hw/boards.h"
#include "hw/clock.h"
#include "xtensa_core.h"
#include "target/xtensa/cpu_esp32s3.h"
#ifdef LQEMU_XTENSA_IMAGE_EXPERIMENT
#include "xtensa_core_chip.h"
#endif

static LqTcgXtensaCore *owned[2];
static MemoryRegion private_ram[2],shared_ram,shared_alias[2];
static uint64_t graph_hz;
static void graph_init(MachineState *machine)
{
    CHECK(bql_locked() && !first_cpu);
    bool s3=!strcmp(getenv("LQEMU_XTENSA_MODEL"),"esp32s3");
    graph_hz=strtoull(getenv("LQEMU_XTENSA_HZ"),NULL,10);
    LqTcgXtensaCoreConfig cfg={s3?"esp32s3-lx7":"esp32-lx6",graph_hz,0};
#ifdef LQEMU_XTENSA_IMAGE_EXPERIMENT
    uint8_t image[65536];size_t image_size=0;
    FILE *descriptor=fopen(getenv("LQEMU_XTENSA_DESCRIPTOR"),"rb");CHECK(descriptor);
    image_size=fread(image,1,sizeof(image),descriptor);CHECK(image_size && image_size<sizeof(image));fclose(descriptor);
    LqTcgXtensaCoreConfig sentinel;memset(&sentinel,0x5a,sizeof(sentinel));
    for(size_t prefix=0;prefix<image_size;++prefix) {
        LqTcgXtensaCoreConfig refused=sentinel;
        CHECK(lq_tcg_xtensa_core_config_image(image,prefix,0,&refused)<0 && !memcmp(&refused,&sentinel,sizeof(refused)));
    }
    LqTcgXtensaCoreConfig plan=sentinel;
    CHECK(lq_tcg_xtensa_core_config_image(image,image_size,2,&plan)==-EINVAL && !memcmp(&plan,&sentinel,sizeof(plan)));
    CHECK(lq_tcg_xtensa_core_config_image(image,image_size,0,&plan)==0);
    CHECK(!strcmp(plan.model,cfg.model) && plan.clock_hz==cfg.clock_hz && plan.core_id==0 && !first_cpu);
#endif
    Error *error=NULL;
    LqTcgXtensaCore *fresh=lq_tcg_xtensa_core_new(OBJECT(machine),"rejected",&error);
    CHECK(fresh && !error && !lq_tcg_xtensa_core_cpu(fresh));
    CHECK(!lq_tcg_xtensa_core_new(OBJECT(machine),"rejected",&error) && error);
    error_free(error);error=NULL;
    for(unsigned i=0;i<4;++i) {
        LqTcgXtensaCoreConfig bad=cfg;
        if(i==0)bad.model="esp32";
        if(i==1)bad.clock_hz=0;
        if(i==2)bad.clock_hz=240000001;
        if(i==3)bad.core_id=2;
        CHECK(lq_tcg_xtensa_core_realize(fresh,&bad,&error)==(i?-EINVAL:-ENOTSUP) && error);
        error_free(error);error=NULL;
        CHECK(!lq_tcg_xtensa_core_realization_started(fresh) && !first_cpu);
    }
    object_ref(OBJECT(fresh));CHECK(lq_tcg_xtensa_core_discard_unrealized(fresh)==-EBUSY);
    object_unref(OBJECT(fresh));CHECK(lq_tcg_xtensa_core_discard_unrealized(fresh)==0);
    CHECK(!object_property_find(OBJECT(machine),"rejected"));
    memory_region_init_ram(&shared_ram,OBJECT(machine),"test-shared",0x1000,&error_abort);
    for(unsigned i=0;i<2;++i) {
        char name[32];snprintf(name,sizeof(name),"core%u",i);
        owned[i]=lq_tcg_xtensa_core_new(OBJECT(machine),name,&error);CHECK(owned[i] && !error);
        snprintf(name,sizeof(name),"private%u",i);
        memory_region_init_ram(&private_ram[i],OBJECT(machine),name,0x1000,&error_abort);
        MemoryRegion *memory=lq_tcg_xtensa_core_memory(owned[i]);
        memory_region_add_subregion(memory,s3?0x40378000:0x40080000,&private_ram[i]);
        snprintf(name,sizeof(name),"shared-alias%u",i);
        memory_region_init_alias(&shared_alias[i],OBJECT(machine),name,&shared_ram,0,0x1000);
        memory_region_add_subregion(memory,0x3f000000,&shared_alias[i]);
        cfg.core_id=i;
        if(i) {
            LqTcgXtensaCoreConfig bad=cfg;bad.core_id=0;
            CHECK(lq_tcg_xtensa_core_realize(owned[i],&bad,&error)==-EBUSY && error);
            error_free(error);error=NULL;
            bad=cfg;bad.model=s3?"esp32-lx6":"esp32s3-lx7";
            CHECK(lq_tcg_xtensa_core_realize(owned[i],&bad,&error)==-EBUSY && error);
            error_free(error);error=NULL;
            bad=cfg;bad.clock_hz=graph_hz==160000000?12000000:160000000;
            CHECK(lq_tcg_xtensa_core_realize(owned[i],&bad,&error)==-EBUSY && error);
            error_free(error);error=NULL;
            CHECK(!lq_tcg_xtensa_core_realization_started(owned[i]));
        }
#ifdef LQEMU_XTENSA_IMAGE_EXPERIMENT
        CHECK(lq_tcg_xtensa_core_realize_image(owned[i],image,image_size,i,&error)==0 && !error);
        CPUState *native=lq_tcg_xtensa_core_cpu(owned[i]);
        CHECK(XTENSA_CPU(native)->env.config->nextint==26 && XTENSA_CPU(native)->env.config->ninterrupt==32);
#else
        CHECK(lq_tcg_xtensa_core_realize(owned[i],&cfg,&error)==0 && !error);
#endif
        CHECK(lq_tcg_xtensa_core_realization_started(owned[i]));
        CHECK(lq_tcg_xtensa_core_discard_unrealized(owned[i])==-EBUSY);
        CHECK(lq_tcg_xtensa_core_realize(owned[i],&cfg,&error)==-EBUSY);
    }
#ifdef LQEMU_XTENSA_IMAGE_EXPERIMENT
    memset(image,0,image_size);
    CHECK(!strcmp(plan.model,cfg.model) && plan.clock_hz==graph_hz);
#endif
}
static void graph_machine_class(ObjectClass *klass,void *data)
{
    MachineClass *mc=MACHINE_CLASS(klass);
    mc->desc="LQEMU owned Xtensa graph fixture";mc->init=graph_init;
    mc->max_cpus=mc->default_cpus=2;mc->default_ram_size=0;
    mc->default_cpu_type=XTENSA_CPU_TYPE_NAME("esp32");
}
static void register_graph_machine(void)
{
    static const TypeInfo info={.name=MACHINE_TYPE_NAME("lqemu-xtensa-core-probe"),
        .parent=TYPE_MACHINE,.class_init=graph_machine_class};
    type_register_static(&info);
}
type_init(register_graph_machine)

static void check_graph(void)
{
    bool s3=!strcmp(getenv("LQEMU_XTENSA_MODEL"),"esp32s3");
    uint32_t at=s3?0x40378000:0x40080000;
    CPUState *cpu[2]={lq_tcg_xtensa_core_cpu(owned[0]),lq_tcg_xtensa_core_cpu(owned[1])};
    CHECK(first_cpu==cpu[0] && CPU_NEXT(first_cpu)==cpu[1]);
    CHECK(cpu[0]->as!=cpu[1]->as && cpu[0]->as!=&address_space_memory);
    CHECK(cpu[0]->memory==lq_tcg_xtensa_core_memory(owned[0]));
    CHECK(cpu[1]->memory==lq_tcg_xtensa_core_memory(owned[1]));
    CHECK(QTAILQ_EMPTY(&get_system_memory()->subregions));
    for(unsigned i=0;i<2;++i) {
        CHECK(clock_get_hz(lq_tcg_xtensa_core_clock(owned[i]))==graph_hz);
        CHECK(clock_get_hz(XTENSA_CPU(cpu[i])->clock)==graph_hz);
        CHECK(XTENSA_CPU(cpu[i])->env.sregs[PRID]==(i?0xabab:0xcdcd));
        if(s3) {
            void *ext=XTENSA_CPU(cpu[i])->env.ext;CHECK(ext && !((uintptr_t)ext&15));
            const uint8_t *bytes=ext;
            for(size_t j=0;j<sizeof(CPUXtensaEsp32s3State);++j)CHECK(!bytes[j]);
        } else CHECK(!XTENSA_CPU(cpu[i])->env.ext);
        uint32_t value=0x12345670+i;
        CHECK(address_space_write(cpu[i]->as,at,MEMTXATTRS_UNSPECIFIED,&value,4)==MEMTX_OK);
    }
    for(unsigned i=0;i<2;++i) {
        uint32_t value=0;
        CHECK(address_space_read(cpu[i]->as,at,MEMTXATTRS_UNSPECIFIED,&value,4)==MEMTX_OK && value==0x12345670+i);
    }
    uint32_t value=0xfeedcafe;
    CHECK(address_space_write(cpu[0]->as,0x3f000000,MEMTXATTRS_UNSPECIFIED,&value,4)==MEMTX_OK);
    value=0;CHECK(address_space_read(cpu[1]->as,0x3f000000,MEMTXATTRS_UNSPECIFIED,&value,4)==MEMTX_OK && value==0xfeedcafe);
    value=0xfacebeef;
    CHECK(address_space_write(cpu[1]->as,0x3f000000,MEMTXATTRS_UNSPECIFIED,&value,4)==MEMTX_OK);
    value=0;CHECK(address_space_read(cpu[0]->as,0x3f000000,MEMTXATTRS_UNSPECIFIED,&value,4)==MEMTX_OK && value==0xfacebeef);
    CHECK(!s3 || XTENSA_CPU(cpu[0])->env.ext!=XTENSA_CPU(cpu[1])->env.ext);
    printf("XTENSA GRAPH cores=2 private=2 shared=1 globalMappings=0 hz=%" PRIu64 " extension=%u\n",graph_hz,s3?2:0);
}
