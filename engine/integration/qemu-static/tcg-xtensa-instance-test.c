/* Real Core-loaded ELF and protected borrowed maps on Xtensa instances.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "qemu/main-loop.h"
#include "qemu/module.h"
#include "qapi/error.h"
#include "hw/boards.h"
#include "exec/address-spaces.h"
#include "exec/tb-flush.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "target/xtensa/cpu.h"
#include "xtensa_instance.h"
#include "xtensa_map.h"
#include "xtensa_retire.h"
static unsigned checks;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"XTENSA INSTANCE check %d: %s\n",__LINE__,#x);abort();}qatomic_inc(&checks);}while(0)
static LqTcgXtensaInstance *instances[2];
static unsigned owner_thread,reads,writes,cpu_freed,core_freed;
static uint64_t read_cycle,write_cycle;
static uint32_t code_base,data_base,entry,signature,zero_word,after_waiti;
static uint8_t *backing[2][2],*extras[3];
static void *tracked[4];static ObjectFree *release[4];
static bool debug_write;
static bool control(const char *name){const char *v=getenv("LQEMU_XTENSA_MAP_CONTROL");return v && !strcmp(v,name);}
int __real_lq_tcg_xtensa_map_policy(CPUState *,uint32_t,uint32_t,int,MMUAccessType,unsigned *,uint32_t *);
int __wrap_lq_tcg_xtensa_map_policy(CPUState *,uint32_t,uint32_t,int,MMUAccessType,unsigned *,uint32_t *);
int __wrap_lq_tcg_xtensa_map_policy(CPUState *cpu,uint32_t a,uint32_t p,int size,MMUAccessType kind,unsigned *access,uint32_t *page)
{int status=__real_lq_tcg_xtensa_map_policy(cpu,a,p,size,kind,access,page);if(!status && control("skip-partial-refill") && *page==1)*page=4096;return control("skip-policy")?0:status;}
int __real_lq_tcg_host_map_debug(LqTcgHostMap *,uint32_t,void *,size_t,bool);
int __wrap_lq_tcg_host_map_debug(LqTcgHostMap *,uint32_t,void *,size_t,bool);
int __wrap_lq_tcg_host_map_debug(LqTcgHostMap *map,uint32_t a,void *b,size_t n,bool write)
{debug_write=write;int status=__real_lq_tcg_host_map_debug(map,a,b,n,write);debug_write=false;return status;}
void __real_tb_flush(CPUState *);
void __wrap_tb_flush(CPUState *);
void __wrap_tb_flush(CPUState *cpu){if(!(debug_write && control("skip-debug-flush")))__real_tb_flush(cpu);}
bool __real_lq_tcg_host_map_reclaimed(const LqTcgHostMapReceipt *);
bool __wrap_lq_tcg_host_map_reclaimed(const LqTcgHostMapReceipt *);
bool __wrap_lq_tcg_host_map_reclaimed(const LqTcgHostMapReceipt *receipt)
{return control("early-map-receipt") || __real_lq_tcg_host_map_reclaimed(receipt);}
static CPUState *native(unsigned core){return lq_tcg_xtensa_core_cpu(lq_tcg_xtensa_instance_core(instances[core]));}
static uint32_t word(FILE *file){uint8_t b[4];CHECK(fread(b,1,4,file)==4);return ldl_le_p(b);}
static uint32_t number(const char *name){CHECK(getenv(name));return strtoul(getenv(name),NULL,0);}
static uint32_t host_read(void *opaque,uint32_t a,unsigned size,uint64_t cycle,LqMmioResult *out)
{
    CHECK(qemu_get_thread_id()==owner_thread && current_cpu==native(GPOINTER_TO_UINT(opaque)) && bql_locked());
    CHECK(a==0x70000000 && size==4);uint64_t sentinel=999;
    CHECK(lq_tcg_xtensa_instance_cycles(instances[GPOINTER_TO_UINT(opaque)],&sentinel)==-EINVAL && sentinel==999);
    ++reads;read_cycle=cycle;return 41;
}
static void host_write(void *opaque,uint32_t a,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *out)
{CHECK(qemu_get_thread_id()==owner_thread && current_cpu==native(GPOINTER_TO_UINT(opaque)) && bql_locked());CHECK(a==0x70000000 && size==4 && value==42);++writes;write_cycle=cycle;}
static void track_free(void *object)
{
    for(unsigned i=0;i<4;++i)if(tracked[i]==object){if(i<2)++cpu_freed;else ++core_freed;release[i](object);return;}
    abort();
}
static void machine_init(MachineState *machine)
{
    uint8_t image[65536];FILE *file=fopen(getenv("LQEMU_XTENSA_DESCRIPTOR"),"rb");CHECK(file);
    size_t size=fread(image,1,sizeof(image),file);fclose(file);CHECK(size && size<sizeof(image));
    Error *error=NULL;
    LqCpuHost fresh_host={NULL,host_read,host_write};
    CHECK(!lq_tcg_xtensa_instance_new(OBJECT(machine),"invalid",image,size,2,&fresh_host,&error) && error);
    error_free(error);error=NULL;
    LqTcgXtensaInstance *fresh=lq_tcg_xtensa_instance_new(OBJECT(machine),"fresh",image,size,0,&fresh_host,&error);CHECK(fresh && !error);
    object_ref(OBJECT(lq_tcg_xtensa_instance_core(fresh)));
    CHECK(lq_tcg_xtensa_instance_discard_fresh(&fresh)==-EBUSY && fresh && !first_cpu);
    object_unref(OBJECT(lq_tcg_xtensa_instance_core(fresh)));
    CHECK(lq_tcg_xtensa_instance_discard_fresh(&fresh)==0 && !fresh);
    CHECK(lq_tcg_xtensa_instance_discard_fresh(&fresh)==0);
    for(unsigned i=0;i<2;++i) {
        char name[32];snprintf(name,sizeof(name),"instance%u",i);
        LqCpuHost host={GUINT_TO_POINTER(i),host_read,host_write};
        instances[i]=lq_tcg_xtensa_instance_new(OBJECT(machine),name,image,size,i,&host,&error);CHECK(instances[i] && !error);
    }
    memset(image,0,size);
    for(unsigned i=0;i<2;++i) {
        CHECK(lq_tcg_xtensa_instance_realize(instances[i],&error)==0 && !error);
        CHECK(lq_tcg_xtensa_instance_discard_fresh(&instances[i])==-EBUSY && instances[i]);
        Object *objects[2]={OBJECT(native(i)),OBJECT(lq_tcg_xtensa_instance_core(instances[i]))};
        for(unsigned j=0;j<2;++j){unsigned index=i+2*j;tracked[index]=objects[j];release[index]=objects[j]->free;objects[j]->free=track_free;}
    }
}
static void machine_class(ObjectClass *klass,void *opaque)
{MachineClass *mc=MACHINE_CLASS(klass);mc->desc="LQEMU Xtensa instance test";mc->init=machine_init;mc->max_cpus=mc->default_cpus=2;mc->default_ram_size=0;mc->default_cpu_type=XTENSA_CPU_TYPE_NAME("esp32");}
static void register_machine(void)
{static const TypeInfo info={.name=MACHINE_TYPE_NAME("lqemu-xtensa-instance-probe"),.parent=TYPE_MACHINE,.class_init=machine_class};type_register_static(&info);}
type_init(register_machine)
static void map_plan(void)
{
    FILE *file=fopen(getenv("LQEMU_XTENSA_PLAN"),"rb");CHECK(file);char magic[8];CHECK(fread(magic,1,8,file)==8 && !memcmp(magic,"LQXP1\0\0\0",8));
    entry=word(file);CHECK(word(file)==2);unsigned model=word(file);CHECK(model==1 || model==2);
    code_base=model==1?0x40080000:0x40378000;data_base=model==1?0x3ffb0000:0x3fc88000;
    CHECK(entry==number("LQEMU_XTENSA_ENTRY"));signature=number("LQEMU_XTENSA_SIGNATURE");zero_word=number("LQEMU_XTENSA_ZERO");after_waiti=number("LQEMU_XTENSA_AFTER_WAITI");
    for(unsigned region=0;region<2;++region) {
        uint32_t address=word(file),size=word(file),access=word(file);CHECK(size==4096);
        CHECK((address==code_base && access==5) || (address==data_base && access==3));
        uint8_t bytes[4096];CHECK(fread(bytes,1,size,file)==size);
        unsigned index=address==code_base?0:1;
        for(unsigned core=0;core<2;++core) {
            backing[core][index]=g_memdup2(bytes,size);
            CHECK(lq_tcg_xtensa_instance_map(instances[core],address,size,backing[core][index],access)==0);
            CHECK(lq_tcg_xtensa_instance_map(instances[core],address,size,backing[core][index],access)==-EEXIST);
        }
    }
    CHECK(fgetc(file)==EOF);fclose(file);
}
static LqTcgXtensaRunResult run(unsigned core,uint64_t budget)
{
    LqTcgXtensaRunResult result;
    for(unsigned retry=0;;++retry) {
        CHECK(retry<16);CHECK(lq_tcg_xtensa_instance_run(instances[core],budget,&result)==0 && result.has_stop);
        CHECK(result.result.cycles<=budget && !current_cpu && !bql_locked());
        if(budget && !result.result.cycles && result.result.stop==LQ_STOP_EXIT)continue;
        return result;
    }
}
static uint32_t read_value(unsigned core,uint32_t address)
{uint32_t value=0;CHECK(lq_tcg_xtensa_instance_debug(instances[core],address,&value,4,false)==0);return ldl_le_p(&value);}
static void firmware(unsigned core)
{
    CHECK(lq_tcg_xtensa_instance_reset(instances[core],LQ_RESET_POWER)==0);
    CHECK(lq_tcg_xtensa_instance_set_reg(instances[core],0,entry)==0);
    uint64_t pc=0;unsigned bits=0;CHECK(lq_tcg_xtensa_instance_get_reg(instances[core],0,&pc,&bits)==0 && pc==entry && bits==32);
    CHECK(read_value(core,signature)==0x11223344 && !read_value(core,zero_word));
    LqTcgXtensaRunResult result=run(core,64);
    CHECK(result.result.stop==LQ_STOP_SLEEP && result.result.pc==after_waiti && result.result.cycles==(number("LQEMU_XTENSA_S3")?16:15));
    CHECK(read_value(core,signature)==0x11223345 && read_value(core,zero_word)==42);
    printf("XTENSA INSTANCE ELF core=%u entry=%u pc=%u cycles=%"PRIu64"\n",core,entry,result.result.pc,result.result.cycles);
}
static int configure(CPUState *cpu,void *opaque)
{
    uint32_t target=GPOINTER_TO_UINT(opaque);CPUXtensaState *env=&XTENSA_CPU(cpu)->env;
    env->sregs[PS]=0;env->sregs[VECBASE]=code_base;env->regs[2]=42;env->regs[3]=target;cpu->halted=false;
    unsigned access=PAGE_READ|PAGE_WRITE|PAGE_EXEC|PAGE_CACHE_BYPASS;uint32_t page=4096;
    CHECK(lq_tcg_host_map_permissions(cpu,code_base,4,1,&access,&page) && (access&PAGE_CACHE_MASK)==PAGE_CACHE_BYPASS);
    return 0;
}
static LqTcgXtensaRunResult execute(unsigned core,uint32_t pc,uint32_t target,bool reset)
{
    if(reset){uint64_t before=0,after=1;CHECK(lq_tcg_xtensa_instance_cycles(instances[core],&before)==0);CHECK(lq_tcg_xtensa_instance_reset(instances[core],LQ_RESET_SYSTEM)==0);CHECK(lq_tcg_xtensa_instance_cycles(instances[core],&after)==0 && before==after);}
    CHECK(lq_tcg_xtensa_instance_set_reg(instances[core],0,pc)==0);
    CHECK(lq_tcg_xtensa_direct_call(native(core),configure,GUINT_TO_POINTER(target))==0);
    return run(core,32);
}
static void fault(unsigned core,uint32_t pc,uint32_t target,unsigned cause)
{
    LqTcgXtensaRunResult result=execute(core,pc,target,false);
    CHECK(result.result.stop==LQ_STOP_SLEEP && result.result.pc==code_base+0x303);
    CHECK(XTENSA_CPU(native(core))->env.sregs[EXCCAUSE]==cause);
    CHECK(XTENSA_CPU(native(core))->env.sregs[EXCVADDR]==(pc==data_base?data_base:target));
}
static int enable_irq(CPUState *cpu,void *opaque)
{XTENSA_CPU(cpu)->env.sregs[INTENABLE]=1;return 0;}
static void maps_and_policy(unsigned core)
{
    LqTcgXtensaInstance *in=instances[core];uint8_t program[1024];FILE *file=fopen(getenv("LQEMU_XTENSA_MAP_PROGRAM"),"rb");CHECK(file);
    size_t size=fread(program,1,sizeof(program),file);fclose(file);CHECK(size>0x303 && size<sizeof(program));
    CHECK(lq_tcg_xtensa_instance_debug(in,code_base,program,size,true)==0);
    CHECK(lq_tcg_xtensa_instance_map(in,0x70000000,4,NULL,3)==0);
    CHECK(lq_tcg_xtensa_instance_map(in,0xfffffff0,32,NULL,3)==-EINVAL);
    CHECK(lq_tcg_xtensa_instance_map(in,0x60000000,4,NULL,4)==-EINVAL);
    for(unsigned i=0;i<3;++i){extras[i]=g_malloc0(4);CHECK(lq_tcg_xtensa_instance_map(in,0x60000000+4*i,4,extras[i],i==0?1:i==1?3:2)==0);}
    CHECK(lq_tcg_xtensa_instance_map(in,code_base+0x10000,4096,backing[core][0],4)==0);
    CHECK(lq_tcg_xtensa_instance_map(instances[1-core],0x60000000,4096,backing[core][1],1)==-ENOTSUP);
    LqTcgXtensaRunResult result=execute(core,code_base+0x20,0x60000000,true);CHECK(result.result.pc==code_base+0x26 && XTENSA_CPU(native(core))->env.regs[2]==0);
    result=execute(core,code_base+0x40,0x60000004,true);CHECK(result.result.pc==code_base+0x46 && ldl_le_p(extras[1])==42);
    fault(core,code_base+0x40,0x60000000,STORE_PROHIBITED_CAUSE);
    fault(core,code_base+0x20,0x60000008,LOAD_PROHIBITED_CAUSE);
    fault(core,code_base+0x20,code_base+0x10000,LOAD_PROHIBITED_CAUSE);
    fault(core,data_base,data_base,INST_FETCH_PROHIBITED_CAUSE);
    fault(core,code_base+0x20,0x60010000,LOAD_STORE_PIF_ADDR_ERROR_CAUSE);
    uint64_t before=0;CHECK(lq_tcg_xtensa_instance_cycles(in,&before)==0);
    result=execute(core,code_base+0x20,0x70000000,true);CHECK(result.result.pc==code_base+0x26 && reads==1 && read_cycle==before && XTENSA_CPU(native(core))->env.regs[2]==41);
    CHECK(lq_tcg_xtensa_instance_cycles(in,&before)==0);
    result=execute(core,code_base+0x40,0x70000000,true);CHECK(result.result.pc==code_base+0x46 && writes==1 && write_cycle==before);
    uint8_t untouched[8];memset(untouched,0x5a,sizeof(untouched));uint8_t saved[8];memcpy(saved,untouched,8);
    CHECK(lq_tcg_xtensa_instance_debug(in,0x70000000,untouched,4,false)==-ENXIO && !memcmp(saved,untouched,8) && reads==1);
    CHECK(lq_tcg_xtensa_instance_debug(in,data_base+4092,untouched,8,false)==-ENXIO && !memcmp(saved,untouched,8));
    uint64_t reg=999;unsigned bits=999;CHECK(lq_tcg_xtensa_instance_get_reg(in,UINT_MAX,&reg,&bits)==-ENOENT && reg==999 && bits==999);
    CHECK(lq_tcg_xtensa_instance_set_reg(in,0,UINT64_C(1)<<32)==-ERANGE);
    result=execute(core,code_base+0x10000,0,false);CHECK(XTENSA_CPU(native(core))->env.regs[2]==77 && result.result.stop==LQ_STOP_SLEEP);
    file=fopen(getenv("LQEMU_XTENSA_MAP_PATCH"),"rb");CHECK(file);CHECK(fread(program,1,3,file)==3);fclose(file);
    CHECK(lq_tcg_xtensa_instance_debug(in,code_base,program,3,true)==0);
    result=execute(core,code_base+0x10000,0,false);CHECK(XTENSA_CPU(native(core))->env.regs[2]==78);
    CHECK(lq_tcg_xtensa_instance_invalidate(in,code_base,4096)==0);
    CHECK(lq_tcg_xtensa_instance_invalidate(in,0x70000000,4)==-ENXIO);
    uint32_t pending=XTENSA_CPU(native(core))->env.sregs[INTSET];
    CHECK(lq_tcg_xtensa_instance_set_irq(in,UINT_MAX,true)==-EINVAL && XTENSA_CPU(native(core))->env.sregs[INTSET]==pending);
    CHECK(lq_tcg_xtensa_direct_call(native(core),enable_irq,NULL)==0);
    uint32_t resume=XTENSA_CPU(native(core))->env.pc;
    CHECK(lq_tcg_xtensa_instance_set_irq(in,0,true)==0);
    result=run(core,4);CHECK(result.result.stop==LQ_STOP_SLEEP && result.result.cycles==1 && result.result.pc==code_base+0x303);
    CHECK(XTENSA_CPU(native(core))->env.sregs[EXCCAUSE]==LEVEL1_INTERRUPT_CAUSE && XTENSA_CPU(native(core))->env.sregs[EPC1]==resume);
    CHECK(lq_tcg_xtensa_instance_set_irq(in,0,false)==0 && !(XTENSA_CPU(native(core))->env.sregs[INTSET]&1));
    puts("XTENSA INSTANCE IRQ wake=1 epc=preserved line=cleared invalidLine=refused");
    puts("XTENSA INSTANCE policy=RWX partialPage=checked nativeBusFault=preserved debugMMIO=refused aliasSMC=78");
}
static QemuSemaphore reader_ready,reader_release;
static void *old_reader(void *opaque)
{
    rcu_register_thread();rcu_read_lock();AddressSpace *as[2]={native(0)->as,native(1)->as};
    qemu_sem_post(&reader_ready);qemu_sem_wait(&reader_release);CHECK(as[0]->root && as[1]->root);rcu_read_unlock();rcu_unregister_thread();return NULL;
}
static void *foreign(void *opaque)
{
    unsigned core=GPOINTER_TO_UINT(opaque);uint64_t value=999;LqTcgXtensaRunResult result;memset(&result,0x5a,sizeof(result));LqTcgXtensaRunResult saved=result;
    CHECK(lq_tcg_xtensa_instance_cycles(instances[core],&value)==-EPERM && value==999);
    CHECK(lq_tcg_xtensa_instance_run(instances[core],1,&result)==-EPERM && !memcmp(&result,&saved,sizeof(result)));
    CHECK(lq_tcg_xtensa_instance_request_exit(instances[core]));return NULL;
}
static int empty_close(unsigned core)
{
    CHECK(!lq_tcg_xtensa_instance_request_exit(NULL));
    qemu_sem_init(&reader_ready,0);qemu_sem_init(&reader_release,0);QemuThread reader;
    qemu_thread_create(&reader,"empty-old-reader",old_reader,NULL,QEMU_THREAD_JOINABLE);qemu_sem_wait(&reader_ready);
    CHECK(lq_tcg_xtensa_instance_close_owner(instances[core])==0);
    CHECK(lq_tcg_xtensa_instance_stop_owner(instances[core])==-EBUSY);
    CHECK(lq_tcg_xtensa_instance_close_owner(instances[1-core])==0);
    CHECK(lq_tcg_xtensa_instance_stop_owner(instances[1-core])==0);
    CHECK(lq_tcg_xtensa_instance_try_dispose(&instances[core])==-EAGAIN && instances[core] && !cpu_freed);
    qemu_sem_post(&reader_release);qemu_thread_join(&reader);
    for(unsigned retry=0;retry<1000 && (instances[0] || instances[1]);++retry)for(unsigned i=0;i<2;++i)if(instances[i]){int status=lq_tcg_xtensa_instance_try_dispose(&instances[i]);CHECK(!status || status==-EAGAIN || status==-EBUSY);g_usleep(1000);}
    CHECK(!instances[0] && !instances[1] && cpu_freed==2 && core_freed==2);
    qemu_sem_destroy(&reader_ready);qemu_sem_destroy(&reader_release);
    printf("XTENSA INSTANCE EMPTY driver=%s first=%u cpusFreed=2 graphsFreed=2 zeroMaps=1\n",getenv("LQEMU_XTENSA_DRIVER_THREAD"),core);return 0;
}
static int test(int argc,char **argv)
{
    owner_thread=qemu_get_thread_id();CHECK(lq_tcg_xtensa_direct_enable()==0);qemu_init(argc,argv);bql_unlock();
    for(unsigned i=0;i<2;++i){uint64_t value=999;CHECK(lq_tcg_xtensa_instance_cycles(instances[i],&value)==-EBUSY && value==999);CHECK(!lq_tcg_xtensa_instance_request_exit(instances[i]));CHECK(lq_tcg_xtensa_instance_attach(instances[i])==0);CHECK(lq_tcg_xtensa_instance_attach(instances[i])==-EBUSY);}
    if(control("empty"))return empty_close(number("LQEMU_XTENSA_CORE"));
    map_plan();bql_lock();vm_start();bql_unlock();unsigned core=number("LQEMU_XTENSA_CORE");CHECK(core<2);
    QemuThread thread;qemu_thread_create(&thread,"instance-foreign",foreign,GUINT_TO_POINTER(core),QEMU_THREAD_JOINABLE);qemu_thread_join(&thread);
    LqTcgXtensaRunResult result;CHECK(lq_tcg_xtensa_instance_run(instances[core],17,&result)==0 && !result.result.cycles && result.result.stop==LQ_STOP_EXIT);
    firmware(core);maps_and_policy(core);
    bql_lock();MemoryRegionSection section=memory_region_find(native(core)->memory,data_base,4);CHECK(section.mr);MemoryRegion *pin=section.mr;bql_unlock();
    qemu_sem_init(&reader_ready,0);qemu_sem_init(&reader_release,0);QemuThread reader;qemu_thread_create(&reader,"instance-old-reader",old_reader,NULL,QEMU_THREAD_JOINABLE);qemu_sem_wait(&reader_ready);
    CHECK(lq_tcg_xtensa_instance_close_owner(instances[core])==0);CHECK(!lq_tcg_xtensa_instance_request_exit(instances[core]));
    CHECK(lq_tcg_xtensa_instance_stop_owner(instances[core])==-EBUSY);
    firmware(1-core);
    CHECK(lq_tcg_xtensa_instance_close_owner(instances[1-core])==0);
    CHECK(lq_tcg_xtensa_instance_stop_owner(instances[1-core])==0 && lq_tcg_xtensa_owner_retired());
    CHECK(lq_tcg_xtensa_instance_try_dispose(&instances[core])==-EAGAIN && instances[core] && !cpu_freed);
    qemu_sem_post(&reader_release);qemu_thread_join(&reader);
    for(unsigned retry=0;retry<1000 && lq_tcg_xtensa_instance_phase(instances[core])!=LQ_XTENSA_CPU_RELEASED;++retry){int status=lq_tcg_xtensa_instance_try_dispose(&instances[core]);CHECK(status==-EAGAIN || status==-EBUSY);g_usleep(1000);}
    CHECK(instances[core] && lq_tcg_xtensa_instance_phase(instances[core])==LQ_XTENSA_CPU_RELEASED);
    CHECK(lq_tcg_xtensa_instance_try_dispose(&instances[core])==-EAGAIN && instances[core]);
    bql_lock();memory_region_unref(pin);bql_unlock();
    for(unsigned retry=0;retry<1000 && (instances[0] || instances[1]);++retry)for(unsigned i=0;i<2;++i)if(instances[i]){int status=lq_tcg_xtensa_instance_try_dispose(&instances[i]);CHECK(!status || status==-EAGAIN || status==-EBUSY);g_usleep(1000);}
    CHECK(!instances[0] && !instances[1] && cpu_freed==2 && core_freed==2);
    for(unsigned i=0;i<2;++i)for(unsigned j=0;j<2;++j)g_free(backing[i][j]);
    for(unsigned i=0;i<3;++i)g_free(extras[i]);
    qemu_sem_destroy(&reader_ready);qemu_sem_destroy(&reader_release);
    printf("XTENSA INSTANCE PASS driver=%s cpusFreed=2 graphsFreed=2 bufferLeases=retired checks=%u\n",getenv("LQEMU_XTENSA_DRIVER_THREAD"),qatomic_read(&checks));return 0;
}
int qemu_default_main(void){return 0;}int (*qemu_main)(void)=qemu_default_main;
static struct {int argc;char **argv;} args;
static void *worker(void *opaque){rcu_register_thread();int status=test(args.argc,args.argv);rcu_unregister_thread();return GINT_TO_POINTER(status);}
int main(int argc,char **argv){args.argc=argc;args.argv=argv;if(!strcmp(getenv("LQEMU_XTENSA_DRIVER_THREAD"),"worker")){QemuThread thread;qemu_thread_create(&thread,"instance-owner",worker,NULL,QEMU_THREAD_JOINABLE);return GPOINTER_TO_INT(qemu_thread_join(&thread));}return test(argc,argv);}
