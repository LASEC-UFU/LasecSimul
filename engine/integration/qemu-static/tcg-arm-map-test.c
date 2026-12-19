/* Real mapped RAM/MMIO, remap, permission faults and subpage boundary.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "arm_map.h"
#include "target/arm/internals.h"
#include "exec/address-spaces.h"
#include "exec/breakpoint.h"
#include "hw/core/tcg-cpu-ops.h"
#include "qemu/main-loop.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"

#define BASE 0x20001000u
#define HANDLER (BASE+0x80)
#define RESUME (BASE+0x100)
#define CODE 0x60000000u
#define DATA (CODE+0x2000)
#define IO (CODE+0x3000)
#define RO (CODE+0x4000)
#define WO (CODE+0x5000)
#define NX (CODE+0x6000)
#define PART (CODE+0x7000)
static LqTcgHostIo bridge;
static LqTcgArmMap map;
static unsigned checks,calls,phase,reads,writes,faults;
static uint64_t delivered;
static bool initialized,ready,done,handler_seen;
static unsigned control;
static uint8_t code_a[4096] QEMU_ALIGNED(4096);
static uint8_t code_b[4096] QEMU_ALIGNED(4096);
static uint8_t ram[4096] QEMU_ALIGNED(4096);
static uint8_t rom[4096] QEMU_ALIGNED(4096);
static uint8_t write_only[4096] QEMU_ALIGNED(4096);
static uint8_t no_execute[4096] QEMU_ALIGNED(4096);
static uint8_t partial_a[4096] QEMU_ALIGNED(4096);
static uint8_t partial_b[4096] QEMU_ALIGNED(4096);
#define CHECK(x) do { if(!(x)){fprintf(stderr,"TCG map check %d: %s\n",__LINE__,#x);abort();}++checks;}while(0)
int __real_tcg_cpu_exec(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);
int __real_lq_tcg_arm_map_add(LqTcgArmMap *,uint32_t,uint32_t,void *,unsigned);
int __wrap_lq_tcg_arm_map_add(LqTcgArmMap *,uint32_t,uint32_t,void *,unsigned);
int __real_lq_tcg_arm_map_remove(LqTcgArmMap *,uint32_t);
int __wrap_lq_tcg_arm_map_remove(LqTcgArmMap *,uint32_t);

int __wrap_lq_tcg_arm_map_add(LqTcgArmMap *context,uint32_t base,uint32_t size,void *host,unsigned access)
{
    if((control==1&&base==WO)||(control==2&&base==NX)) {
        access|=control==1 ? LQ_ACCESS_READ : LQ_ACCESS_EXEC;
        puts("TCG map fault injection: permission widened");fflush(stdout);
    }
    return __real_lq_tcg_arm_map_add(context,base,size,host,access);
}
int __wrap_lq_tcg_arm_map_remove(LqTcgArmMap *context,uint32_t base)
{
    if(control==3&&base==CODE&&bql_locked()) {
        puts("TCG map fault injection: detach discarded");fflush(stdout);return 0;
    }
    return __real_lq_tcg_arm_map_remove(context,base);
}

static uint32_t read_host(void *opaque,uint32_t addr,unsigned size,uint64_t cycle,LqMmioResult *r)
{
    CHECK(opaque==&map&&phase==2&&addr==IO&&size==4&&cycle==7);++reads;return 23;
}
static void write_host(void *opaque,uint32_t addr,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *r)
{
    CHECK(opaque==&map&&phase==2&&addr==IO&&size==4&&value==85&&cycle==8);++writes;r->exit=true;
}
static void write32(CPUState *cpu,hwaddr addr,uint32_t value)
{
    uint8_t bytes[4];stl_le_p(bytes,value);
    CHECK(address_space_write(cpu_get_address_space(cpu,0),addr,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
}
static bool probe(CPUState *cpu,uint32_t addr,MMUAccessType access,int size)
{
    CPUTLBEntryFull full={0};
    return cpu->cc->tcg_ops->tlb_fill_align(cpu,&full,addr,access,
          arm_env_mmu_index(&ARM_CPU(cpu)->env),size==1 ? MO_8 : size==2 ? MO_16 : MO_32,size,true,0);
}
static void initial(CPUState *cpu)
{
    LqCpuHost host={&map,read_host,write_host};
    CHECK(lq_tcg_host_io_init(&bridge,cpu,&host));
    CHECK(lq_tcg_arm_map_init(&map,&bridge)==0);
    LqTcgArmMap duplicate={0};
    CHECK(lq_tcg_arm_map_init(&duplicate,&bridge)==-EEXIST);
    CHECK(lq_tcg_arm_map_add(&map,CODE,4096,code_a,7)==0);
    CHECK(lq_tcg_arm_map_add(&map,DATA,4096,ram,3)==0);
    CHECK(lq_tcg_arm_map_add(&map,IO,4096,NULL,3)==0);
    CHECK(lq_tcg_arm_map_add(&map,RO,4096,rom,5)==0);
    CHECK(lq_tcg_arm_map_add(&map,WO,4096,write_only,2)==0);
    CHECK(lq_tcg_arm_map_add(&map,NX,4096,no_execute,3)==0);
    CHECK(lq_tcg_arm_map_add(&map,PART,1,partial_a,1)==0);
    CHECK(lq_tcg_arm_map_add(&map,PART+1,1,partial_b,2)==0);
    LqTcgArmMapping *before=map.regions;
    CHECK(lq_tcg_arm_map_add(&map,CODE+1,1,ram,3)==-EEXIST);
    CHECK(lq_tcg_arm_map_add(&map,CODE-1,2,ram,3)==-EEXIST);
    CHECK(lq_tcg_arm_map_add(&map,BASE,2,ram,3)==-EEXIST);
    CHECK(lq_tcg_arm_map_add(&map,CODE+0x9000,0,ram,3)==-EINVAL);
    CHECK(lq_tcg_arm_map_add(&map,UINT32_MAX,2,ram,3)==-EINVAL);
    CHECK(lq_tcg_arm_map_add(&map,CODE+0x9000,4096,ram,0)==-EINVAL);
    CHECK(lq_tcg_arm_map_add(&map,CODE+0x9000,4096,ram,8)==-EINVAL);
    CHECK(lq_tcg_arm_map_add(&map,CODE+0x9000,4096,NULL,7)==-EINVAL);
    CHECK(map.regions==before);
    CHECK(probe(cpu,CODE,MMU_INST_FETCH,2));
    CHECK(probe(cpu,RO,MMU_DATA_LOAD,4)&&!probe(cpu,RO,MMU_DATA_STORE,4));
    if(control!=1)CHECK(!probe(cpu,WO,MMU_DATA_LOAD,4));
    CHECK(probe(cpu,WO,MMU_DATA_STORE,4));
    if(control!=2)CHECK(!probe(cpu,NX,MMU_INST_FETCH,2));
    CHECK(probe(cpu,NX,MMU_DATA_LOAD,4));
    CHECK(probe(cpu,PART,MMU_DATA_LOAD,1)&&!probe(cpu,PART,MMU_DATA_LOAD,2));
    CHECK(lq_tcg_arm_map_remove(&map,CODE+0x9000)==-ENOENT);
    write32(cpu,0x20000010,HANDLER|1);write32(cpu,0xe000ed08,0x20000000);
    write32(cpu,0xe000ed24,1u<<16);
}
static void setup(CPUState *cpu)
{
    CPUARMState *env=&ARM_CPU(cpu)->env;
    env->regs[13]=0x2001f000;
    env->regs[0]=17;env->regs[2]=0xdeadbeef;env->regs[6]=0;
    if(phase<2)env->regs[15]=CODE;
    else if(phase==2){env->regs[15]=BASE;env->regs[1]=DATA;env->regs[4]=IO;}
    else {
        write32(cpu,0xe000ed28,UINT32_MAX);
        CHECK(cpu_breakpoint_insert(cpu,HANDLER,BP_GDB,NULL)==0);
        env->regs[1]=phase==3 ? RO : phase==4 ? WO : PART;
        env->regs[15]=phase==3 ? BASE+0x40 : phase==4 ? BASE+0x50 : phase==5 ? NX : BASE+0x60;
        handler_seen=false;
    }
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    CHECK(++calls<2000);
    bql_lock();
    if(!initialized){initial(cpu);initialized=true;}
    if(!ready){setup(cpu);ready=true;}
    bql_unlock();
    CHECK(lq_tcg_arm_map_remove(&map,CODE)==-EINVAL);
    LqTcgPreparedResult result;
    uint64_t target=phase<2 ? 2 : phase==2 ? 5 : 32;
    CHECK(lq_tcg_host_run_prepared(&bridge,target-delivered,__real_tcg_cpu_exec,&result));
    delivered+=result.slots;CHECK(delivered<=target);
    bql_lock();CPUARMState *env=&ARM_CPU(cpu)->env;
    if(result.exception==EXCP_DEBUG) {
        CHECK(phase>=3&&!handler_seen&&env->regs[15]==HANDLER&&env->v7m.exception==4);
        CHECK((env->v7m.cfsr[M_REG_NS]&3)==(phase==5 ? 1 : 2));
        CHECK(env->regs[0]==17&&env->regs[2]==0xdeadbeef&&rom[0]==0x11);
        if(phase==6)CHECK(env->regs[6]==0xaa);
        CHECK(cpu_breakpoint_remove(cpu,HANDLER,BP_GDB)==0);
        handler_seen=true;++faults;
        printf("TCG map fault: phase=%u cfsr=%u r0=%u r2=%u\n",phase,env->v7m.cfsr[M_REG_NS],env->regs[0],env->regs[2]);
        bql_unlock();fflush(stdout);return EXCP_INTERRUPT;
    }
    if(delivered==target) {
        if(phase<2) {
            CHECK(env->regs[0]==(phase==0 ? 1 : 9)&&env->regs[15]==CODE+2);
            if(phase==0) {
                MemoryRegionSection held=memory_region_find(map.root,CODE,4096);
                CHECK(held.mr&&memory_region_get_ram_ptr(held.mr)==code_a);
                CHECK(lq_tcg_arm_map_remove(&map,CODE)==0);
                CHECK(lq_tcg_arm_map_remove(&map,CODE)==-ENOENT);
                CHECK(memory_region_get_ram_ptr(held.mr)==code_a&&code_a[0]==1);
                CHECK(lq_tcg_arm_map_add(&map,CODE,4096,code_b,7)==0);
                memory_region_unref(held.mr);
            }
        } else if(phase==2) {
            CHECK(env->regs[0]==85&&env->regs[2]==85&&env->regs[3]==23&&ldl_le_p(ram)==85);
            CHECK(reads==1&&writes==1&&bridge.mmio_exit&&env->regs[15]==BASE+10);
        } else CHECK(handler_seen&&env->v7m.exception==0&&env->regs[15]==RESUME);
        printf("TCG map phase: phase=%u r0=%u faults=%u\n",phase,env->regs[0],faults);
        delivered=0;ready=false;
        if(++phase==7) {
            MemoryRegion *root=map.root;
            CHECK(lq_tcg_arm_map_destroy(&map)==0&&!map.registered&&!map.regions);
            for(unsigned i=0;i<8;++i) {
                MemoryRegionSection section=memory_region_find(root,CODE+i*4096,4096);
                CHECK(!section.mr);
            }
            CHECK(lq_tcg_arm_map_init(&map,&bridge)==0&&lq_tcg_arm_map_destroy(&map)==0);
            CHECK(faults==4);done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
        }
    }
    bql_unlock();fflush(stdout);return result.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();qemu_cleanup(status);CHECK(done);
    printf("TCG map: checks=%u phases=7 remap_r0=9 direct_ram=1 mmio=2 faults=4 subpage=1 detached=1\n",checks);return status;
}
int(*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu&&!CPU_NEXT(first_cpu));
    const char *mode=getenv("LQEMU_TCG_MAPPING_CONTROL");
    control=mode&&!strcmp(mode,"widen-read") ? 1 : mode&&!strcmp(mode,"widen-exec") ? 2 : mode&&!strcmp(mode,"no-detach") ? 3 : 0;
    CHECK(lq_tcg_arm_map_init(&map,&bridge)==-EINVAL);
    static const uint8_t code[]={0x55,0x20,8,0x60,0x0a,0x68,0x23,0x68,0x20,0x60,0xfe,0xe7};
    static const uint8_t handler[]={1,0x4d,6,0x95,0x70,0x47,0,0xbf,0,0x11,0,0x20};
    static const uint8_t store[]={8,0x60,0xfe,0xe7},load[]={0x0a,0x68,0xfe,0xe7};
    static const uint8_t cross[]={0x0e,0x78,0x0a,0x88,0xfe,0xe7},loop[]={0xfe,0xe7};
    AddressSpace *space=&address_space_memory;
    CHECK(address_space_write(space,BASE,MEMTXATTRS_UNSPECIFIED,code,sizeof(code))==MEMTX_OK);
    CHECK(address_space_write(space,HANDLER,MEMTXATTRS_UNSPECIFIED,handler,sizeof(handler))==MEMTX_OK);
    CHECK(address_space_write(space,BASE+0x40,MEMTXATTRS_UNSPECIFIED,store,sizeof(store))==MEMTX_OK);
    CHECK(address_space_write(space,BASE+0x50,MEMTXATTRS_UNSPECIFIED,load,sizeof(load))==MEMTX_OK);
    CHECK(address_space_write(space,BASE+0x60,MEMTXATTRS_UNSPECIFIED,cross,sizeof(cross))==MEMTX_OK);
    CHECK(address_space_write(space,RESUME,MEMTXATTRS_UNSPECIFIED,loop,sizeof(loop))==MEMTX_OK);
    memcpy(code_a,(uint8_t[]){1,0x20,0xfe,0xe7},4);
    memcpy(code_b,(uint8_t[]){9,0x20,0xfe,0xe7},4);
    memcpy(no_execute,(uint8_t[]){99,0x20,0xfe,0xe7},4);
    rom[0]=0x11;partial_a[0]=0xaa;partial_b[0]=0xbb;
    ARM_CPU(first_cpu)->env.thumb=1;vm_start();return qemu_default_main();
}
