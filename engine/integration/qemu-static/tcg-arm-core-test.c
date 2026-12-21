/* CPU construction without the legacy STM32 machine, then real Thumb/MMIO/IRQ.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu-main.h"
#include "qemu/module.h"
#include "qemu/main-loop.h"
#include "qemu/rcu.h"
#include "hw/boards.h"
#include "hw/clock.h"
#include "hw/arm/armv7m.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "exec/memory-internal.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/cpus.h"
#include "sysemu/reset.h"
#include "lqemu/cpu-lifecycle.h"
#include "lqemu/cpu-debug-exit.h"
#include "lqemu/rcu-lifecycle.h"
#include "lqemu/stop-protocol.h"
#include "tcg/tcg.h"
#include "runtime_shutdown.h"
#include "runtime_empty.h"
#include "arm_runtime.h"
#include "lqemu/cpu_checked.h"
#include "lasecsimul/lqemu_inproc.h"
#include "arm_core.h"
#include "arm_slice.h"
#include "accel/tcg/tcg-accel-ops-icount.h"
#include "arm_irq.h"
#include "arm_reset.h"
#include "arm_map.h"
#include "arm_restore_cpu.h"
#include "arm_restore.h"
#include "clock_idle.h"
#include "ptimer_core.h"
#include "ptimer_snapshot.h"
#include "migration/vmstate.h"
#include "migration/qemu-file.h"

static LqTcgArmCore *core;
static LqTcgHostIo io;
static LqTcgArmRunner runner;
static bool run_transaction;
static bool instance_mode;
static unsigned pair_prepares, pair_finishes, owned_slices;
static unsigned slice_work;
static LqTcgHostRegion host_region;
static LqTcgArmMap owned_map;
static LqTcgArmMapRetirement map_retirement, empty_map_retirement;
static bool owned_mappings;
static bool restore_cpu;
static bool restore_state;
static bool restore_core;
static bool chip_config;
static uint64_t model_period_ps=62500;
static bool snapshot_bound;
static int64_t state_shift_ps;
static Object *pinned_mapping;
static MemoryRegion flash, ram, mmio;
static uint8_t *flash_data, *ram_data;
static unsigned checks, phase, calls, reads, writes;
static uint64_t delivered, total_guest;
static bool initialized, done;
static int64_t origin;
static bool retire_devices;
static bool retire_address_spaces;
static bool owner_fiber, fiber_returned, retire_cpu, seed_debug_points, dispose_graph, release_runtime;
static void *host_fiber;
static QemuSemaphore machine_ready, owner_finished, graph_finished, cleanup_ready;
static void *watched_code;
static QemuThread *callback_thread;
static unsigned callback_joins;
static unsigned io_thread_id;
static unsigned watched_rcu_thread, owner_rcu_detached;
static bool owner_pool_present;
static bool empty_check_started;
static bool runtime_bridge_mode;
static bool public_engine_mode,public_force_service;
typedef struct MainArguments { int argc; char **argv; } MainArguments;
static unsigned queued_probe;
static uintptr_t watched_free[27];
static unsigned observed_free[27];
static QemuSemaphore reader_ready, reader_inspect, reader_checked, reader_release;
static AddressSpace *reader_space;
static CPUState *reader_cpu;
static ARMv7MState *graph_system;
static FlatView *graph_view;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"ARM core check %d: %s\n",__LINE__,#x);abort(); } qatomic_inc(&checks); } while (0)

void __real_icount_prepare_for_run(CPUState *, int64_t);
void __real_icount_process_data(CPUState *);
void __wrap_icount_prepare_for_run(CPUState *, int64_t);
void __wrap_icount_process_data(CPUState *);
int __real_tcg_cpu_exec(CPUState *);
void __wrap_icount_prepare_for_run(CPUState *cpu,int64_t budget)
{
    ++pair_prepares;__real_icount_prepare_for_run(cpu,budget);
}
void __wrap_icount_process_data(CPUState *cpu)
{
    ++pair_finishes;__real_icount_process_data(cpu);
}
static int slice_never(CPUState *cpu) {abort();}
static int slice_service(CPUState *cpu) {return 0x6fff;}
static void slice_work_probe(CPUState *cpu,run_on_cpu_data data)
{
    CHECK(current_cpu==cpu && qemu_cpu_is_self(cpu) && bql_locked());++slice_work;
}
static int checked_slice(uint64_t limit,int (*execute)(CPUState *),LqTcgArmRunResult *out)
{
    unsigned prepared=pair_prepares,finished=pair_finishes;
    int status=lq_tcg_arm_run_slice(&runner,limit,execute,out);
    CHECK(pair_prepares==prepared+1 && pair_finishes==finished+1);
    CHECK(!runner.io->cpu->icount_budget && !runner.io->cpu->icount_extra &&
          !runner.io->cpu->neg.icount_decr.u16.low && !bql_locked());
    ++owned_slices;return status;
}
static void slice_entry_checks(CPUState *cpu)
{
    LqTcgArmRunResult result,before;memset(&result,0xa5,sizeof(result));before=result;
    unsigned prepared=pair_prepares,finished=pair_finishes;
    CHECK(lq_tcg_arm_run_slice(NULL,1,slice_never,&result)==-EINVAL);
    CHECK(lq_tcg_arm_run_slice(&runner,1,NULL,&result)==-EINVAL);
    CHECK(lq_tcg_arm_run_slice(&runner,1,slice_never,NULL)==-EINVAL);
    bql_lock();CHECK(lq_tcg_arm_run_slice(&runner,1,slice_never,&result)==-EINVAL);bql_unlock();
    io.active=true;CHECK(lq_tcg_arm_run_slice(&runner,1,slice_never,&result)==-EINVAL);io.active=false;
    cpu->icount_budget=1;CHECK(lq_tcg_arm_run_slice(&runner,1,slice_never,&result)==-EBUSY);cpu->icount_budget=0;
    uint64_t cycles=io.cycles;io.cycles=UINT64_MAX;
    CHECK(lq_tcg_arm_run_slice(&runner,1,slice_never,&result)==-ERANGE);io.cycles=cycles;
    CHECK(pair_prepares==prepared && pair_finishes==finished && !memcmp(&result,&before,sizeof(result)));
    bql_lock();async_run_on_cpu(cpu,slice_work_probe,RUN_ON_CPU_NULL);bql_unlock();
    CHECK(!slice_work);
    CHECK(checked_slice(0,slice_never,&result)==0 && result.has_stop &&
          result.result.stop==(cpu->halted?LQ_STOP_SLEEP:LQ_STOP_BUDGET) && !result.result.cycles && !result.result.instructions);
    CHECK(slice_work==1);
    CHECK(checked_slice(1,slice_service,&result)==1 && !result.has_stop &&
          result.native.exception==0x6fff && !result.result.cycles && !result.result.instructions);
    CHECK(io.cycles==cycles);
    bql_lock();
    uint32_t pc=ARM_CPU(cpu)->env.regs[15];
    CHECK(cpu_breakpoint_insert(cpu,pc,BP_GDB,NULL)==0);
    bql_unlock();
    unsigned attempts=0;
    do {
        CHECK(++attempts<=4);
        CHECK(checked_slice(1,__real_tcg_cpu_exec,&result)==0 && result.has_stop &&
              !result.result.instructions && !result.result.cycles && result.result.pc==pc);
    } while(result.result.stop==LQ_STOP_EXIT);
    CHECK(result.result.stop==LQ_STOP_BREAKPOINT && io.cycles==cycles);
    bql_lock();CHECK(cpu_breakpoint_remove(cpu,pc,BP_GDB)==0);bql_unlock();
    puts("ARM slice breakpoint: stopped=1 instructions=0");
    puts("ARM slice CPU work: processed=1 beforeExecute=1");
    puts("ARM slice entry: refused=7 zero=1 service=1 balanced=1");
}
int __wrap_tcg_cpu_exec(CPUState *);
void __real_g_free(void *);
void __wrap_g_free(void *);
void __real_qemu_vfree(void *);
void __wrap_qemu_vfree(void *);
void __real_rcu_unregister_thread(void);
void __wrap_rcu_unregister_thread(void);
static void queued_work(CPUState *, run_on_cpu_data);
void __real_qemu_thread_create(QemuThread *,const char *,void *(*)(void *),void *,int);
void __wrap_qemu_thread_create(QemuThread *,const char *,void *(*)(void *),void *,int);
void *__real_qemu_thread_join(QemuThread *);
void *__wrap_qemu_thread_join(QemuThread *);
void __wrap_qemu_thread_create(QemuThread *thread,const char *name,void *(*entry)(void *),void *arg,int mode)
{
    if(!strcmp(name,"call_rcu")) callback_thread=thread;
    __real_qemu_thread_create(thread,name,entry,arg,mode);
}
void *__wrap_qemu_thread_join(QemuThread *thread)
{
    void *result=__real_qemu_thread_join(thread);
    if(thread==callback_thread) qatomic_inc(&callback_joins);
    return result;
}
static void *quiescent_runtime_reader(void *opaque)
{
    rcu_register_thread();
    qemu_sem_post(&reader_ready);qemu_sem_wait(&reader_release);
    rcu_unregister_thread();return NULL;
}

void __wrap_rcu_unregister_thread(void)
{
    __real_rcu_unregister_thread();
    unsigned watched=qatomic_read(&watched_rcu_thread);
    if (watched && watched==qemu_get_thread_id()) qatomic_inc(&owner_rcu_detached);
}

static void observe_free(void *pointer)
{
    for (unsigned i=0;i<G_N_ELEMENTS(watched_free);++i) {
        uintptr_t watched=qatomic_read(&watched_free[i]);
        if (watched && watched==(uintptr_t)pointer &&
            qatomic_cmpxchg(&watched_free[i],watched,0)==watched)
            qatomic_inc(&observed_free[i]);
    }
}
void __wrap_g_free(void *pointer) { observe_free(pointer);__real_g_free(pointer); }
void __wrap_qemu_vfree(void *pointer) { observe_free(pointer);__real_qemu_vfree(pointer); }

static void *held_as_reader(void *opaque)
{
    rcu_register_thread();
    rcu_read_lock();
    const char *name=reader_space->name;
    size_t bytes=strlen(name);
    qemu_sem_post(&reader_ready);
    qemu_sem_wait(&reader_inspect);
    /* The old AS/name must still exist while this reader holds the epoch. */
    g_assert(!qatomic_read(&observed_free[1]));
    g_assert(reader_space->name==name && strlen(name)==bytes);
    qemu_sem_post(&reader_checked);
    qemu_sem_wait(&reader_release);
    rcu_read_unlock();
    rcu_unregister_thread();
    return NULL;
}
static void *held_cpu_reader(void *opaque)
{
    rcu_register_thread();rcu_read_lock();
    qemu_sem_post(&reader_ready);qemu_sem_wait(&reader_inspect);
    g_assert(!qatomic_read(&observed_free[2]) && !qatomic_read(&observed_free[3]));
    g_assert(!strcmp(object_get_typename(OBJECT(reader_cpu)),ARM_CPU_TYPE_NAME("cortex-m4")));
    qemu_sem_post(&reader_checked);qemu_sem_wait(&reader_release);
    rcu_read_unlock();rcu_unregister_thread();return NULL;
}
static void *held_backing_reader(void *opaque)
{
    rcu_register_thread();rcu_read_lock();
    qemu_sem_post(&reader_ready);qemu_sem_wait(&reader_release);
    rcu_read_unlock();rcu_unregister_thread();return NULL;
}
static void check_caller_backing(void)
{
    if(owned_mappings) {
        CHECK(!core && bql_locked() && !owned_map.registered && !lq_tcg_arm_map_bound(&io));
        CHECK(lq_tcg_arm_map_reclaimed(&map_retirement));
        CHECK(qatomic_read(&observed_free[9])==1 && qatomic_read(&observed_free[10])==1);
        for(unsigned i=16;i<19;++i) CHECK(qatomic_read(&observed_free[i])==1);
        CHECK(!qatomic_read(&observed_free[11]) && !qatomic_read(&observed_free[12]));
        g_free(flash_data);g_free(ram_data);flash_data=ram_data=NULL;
        CHECK(qatomic_read(&observed_free[11])==1 && qatomic_read(&observed_free[12])==1);
        puts("ARM core backing: regions=3 ramBlocksFreed=2 hostBuffersFreed=2 preallocatedPreserved=1");
        puts("ARM core owned map: regions=3 metadataFreed=3 heldView=1 registryDetached=1 emptyRegistry=refused");
        return;
    }
    CHECK(!core && bql_locked() && flash.ram_block && ram.ram_block);
    qatomic_set(&watched_free[9],(uintptr_t)flash.ram_block);
    qatomic_set(&watched_free[10],(uintptr_t)ram.ram_block);
    qatomic_set(&watched_free[11],(uintptr_t)flash_data);
    qatomic_set(&watched_free[12],(uintptr_t)ram_data);
    qemu_sem_init(&reader_ready,0);qemu_sem_init(&reader_release,0);
    QemuThread reader;
    qemu_thread_create(&reader,"core-backing-reader",held_backing_reader,NULL,QEMU_THREAD_JOINABLE);
    qemu_sem_wait(&reader_ready);
    object_unparent(OBJECT(&mmio));object_unparent(OBJECT(&flash));object_unparent(OBJECT(&ram));
    CHECK(OBJECT(&mmio)->ref==0 && OBJECT(&flash)->ref==0 && OBJECT(&ram)->ref==0);
    CHECK(!qatomic_read(&observed_free[9]) && !qatomic_read(&observed_free[10]));
    CHECK(!qatomic_read(&observed_free[11]) && !qatomic_read(&observed_free[12]));
    qemu_sem_post(&reader_release);bql_unlock();
    qemu_thread_join(&reader);drain_call_rcu();bql_lock();
    CHECK(qatomic_read(&observed_free[9])==1 && qatomic_read(&observed_free[10])==1);
    CHECK(!qatomic_read(&observed_free[11]) && !qatomic_read(&observed_free[12]));
    g_free(flash_data);g_free(ram_data);flash_data=ram_data=NULL;
    CHECK(qatomic_read(&observed_free[11])==1 && qatomic_read(&observed_free[12])==1);
    qemu_sem_destroy(&reader_ready);qemu_sem_destroy(&reader_release);
    printf("ARM core backing: regions=3 ramBlocksFreed=2 hostBuffersFreed=2 preallocatedPreserved=1\n");
}
static void check_cpu_retirement(void)
{
    CPUState *cpu=first_cpu;CHECK(cpu && bql_locked());
    CHECK(!lq_tcg_arm_core_cpu_reclaimed(core));
    CHECK(lq_tcg_arm_core_release_cpu(core)==-EBUSY);
    CHECK(lq_tcg_arm_core_retire_cpu(NULL)==-EINVAL);
    bql_unlock();CHECK(lq_tcg_arm_core_retire_cpu(core)==-EINVAL);bql_lock();
    CHECK(lqemu_vmstate_opaque_entries(cpu)==2 && lqemu_arm_mpu_storage(cpu,false)==96);
    qatomic_set(&watched_free[2],(uintptr_t)cpu);
    qatomic_set(&watched_free[3],(uintptr_t)cpu->tb_jmp_cache);
    CHECK(cpu->tb_jmp_cache && !qatomic_read(&observed_free[2]));
    reader_cpu=cpu;
    qemu_sem_init(&reader_ready,0);qemu_sem_init(&reader_inspect,0);
    qemu_sem_init(&reader_checked,0);qemu_sem_init(&reader_release,0);
    QemuThread reader;
    qemu_thread_create(&reader,"core-cpu-reader",held_cpu_reader,NULL,QEMU_THREAD_JOINABLE);
    qemu_sem_wait(&reader_ready);
    CHECK(lq_tcg_arm_core_retire_cpu(core)==0);
    CHECK(!first_cpu && !qdev_is_realized(DEVICE(cpu)) && !cpu->tb_jmp_cache);
    CHECK(!cpu->gdb_regs && !cpu->gdb_num_regs && !cpu->gdb_num_g_regs && !lqemu_vmstate_opaque_entries(cpu));
    CHECK(!lq_tcg_arm_core_cpu_reclaimed(core));
    CHECK(!qatomic_read(&observed_free[3]) && !qatomic_read(&observed_free[2]));
    CHECK(lq_tcg_arm_core_release_cpu(core)==-EBUSY);
    qemu_sem_post(&reader_inspect);qemu_sem_wait(&reader_checked);
    qemu_sem_post(&reader_release);bql_unlock();
    qemu_thread_join(&reader);drain_call_rcu();bql_lock();
    CHECK(lq_tcg_arm_core_cpu_reclaimed(core) && qatomic_read(&observed_free[3])==1);
    CHECK(lq_tcg_arm_core_retire_cpu(core)==0);
    object_ref(OBJECT(cpu));CHECK(lq_tcg_arm_core_release_cpu(core)==-EBUSY);
    CHECK(!qatomic_read(&observed_free[2]));object_unref(OBJECT(cpu));
    CHECK(lq_tcg_arm_core_release_cpu(core)==0);
    CHECK(qatomic_read(&observed_free[2])==1 && !first_cpu);
    CHECK(!lq_tcg_arm_runner_request_exit(&runner));
    bql_unlock();
    LqTcgArmRunResult result, before;
    memset(&result,0xa5,sizeof(result));before=result;
    CHECK(lq_tcg_arm_run_resolved(&runner,1,__real_tcg_cpu_exec,&result)==-EINVAL);
    CHECK(!memcmp(&result,&before,sizeof(result)));bql_lock();
    CHECK(lq_tcg_arm_core_release_cpu(core)==0 && lq_tcg_arm_core_retire_cpu(core)==0);
    Error *error=NULL;
    LqTcgArmCore *retry=lq_tcg_arm_core_new(OBJECT(current_machine),"after-retirement",&error);
    CHECK(retry && !error);
    LqTcgArmCoreConfig cfg={"cortex-m4f",16000000,96,4};
    CHECK(lq_tcg_arm_core_realize(retry,&cfg,&error)==-EBUSY && error);
    error_free(error);CHECK(!first_cpu && lq_tcg_arm_core_discard_unrealized(retry)==0);
    qemu_sem_destroy(&reader_ready);qemu_sem_destroy(&reader_inspect);
    qemu_sem_destroy(&reader_checked);qemu_sem_destroy(&reader_release);
    printf("ARM core CPU: registered=0 vmstate=0 gdb=0 cacheFreed=1 cpuFreed=1 mpu=96 runtimeRestart=refused graph=retained\n");
}
static void check_graph_disposal(void)
{
    CHECK(core && graph_system && graph_view && bql_locked());
    MemoryRegion *root=lq_tcg_arm_core_memory(core);
    Clock *root_clock=lq_tcg_arm_core_clock(core);
    Clock *tick_clock=graph_system->systick[M_REG_NS].cpuclk;
    Clock *dwt_clock=graph_system->dwt.cpuclk;
    qemu_irq irq=qdev_get_gpio_in(DEVICE(graph_system),0);
    qatomic_set(&watched_free[4],(uintptr_t)core);
    qatomic_set(&watched_free[5],(uintptr_t)root_clock);
    qatomic_set(&watched_free[6],(uintptr_t)tick_clock);
    qatomic_set(&watched_free[7],(uintptr_t)irq);
    qatomic_set(&watched_free[8],(uintptr_t)dwt_clock);
    CHECK(lq_tcg_arm_core_dispose(NULL)==-EINVAL);
    bql_unlock();CHECK(lq_tcg_arm_core_dispose(&core)==-EINVAL);bql_lock();
    CHECK(lq_tcg_arm_core_dispose(&core)==-EBUSY); /* Caller mappings remain. */
    if(!owned_mappings) {
        memory_region_transaction_begin();
        memory_region_del_subregion(root,&mmio);memory_region_del_subregion(root,&ram);
        memory_region_del_subregion(root,&flash);memory_region_transaction_commit();
    }
    CHECK(lq_tcg_arm_core_dispose(&core)==-EBUSY); /* Real retained old FlatView. */
    CHECK(core && graph_system->board_memory==root && !qatomic_read(&observed_free[4]));
    flatview_unref(graph_view);graph_view=NULL;
    bql_unlock();drain_call_rcu();
    if(owned_mappings) {
        CHECK(!lq_tcg_arm_map_reclaimed(&map_retirement));
        CHECK(pinned_mapping && !qatomic_read(&observed_free[17]) && !qatomic_read(&observed_free[10]));
        bql_lock();
        object_unref(pinned_mapping);pinned_mapping=NULL;
        bql_unlock();
        /* One drain fences callbacks queued before it, not RAM retirement
         * recursively enqueued by a FlatView finalizer. Poll the receipt. */
        for(unsigned i=0;i<32 && !lq_tcg_arm_map_reclaimed(&map_retirement);++i) drain_call_rcu();
        CHECK(lq_tcg_arm_map_reclaimed(&map_retirement));
        CHECK(lq_tcg_arm_map_reclaimed(&empty_map_retirement));
    }
    bql_lock();
    object_ref(OBJECT(core));
    CHECK(lq_tcg_arm_core_dispose(&core)==-EBUSY);object_unref(OBJECT(core));
    object_ref(OBJECT(&graph_system->systick[M_REG_NS]));
    CHECK(lq_tcg_arm_core_dispose(&core)==-EBUSY);object_unref(OBJECT(&graph_system->systick[M_REG_NS]));
    object_ref(OBJECT(root_clock));
    CHECK(lq_tcg_arm_core_dispose(&core)==-EBUSY);object_unref(OBJECT(root_clock));
    object_ref(OBJECT(tick_clock));
    CHECK(lq_tcg_arm_core_dispose(&core)==-EBUSY);object_unref(OBJECT(tick_clock));
    object_ref(OBJECT(&graph_system->container));
    CHECK(lq_tcg_arm_core_dispose(&core)==-EBUSY);object_unref(OBJECT(&graph_system->container));
    object_ref(OBJECT(root));
    CHECK(lq_tcg_arm_core_dispose(&core)==-EBUSY);object_unref(OBJECT(root));
    object_ref(OBJECT(irq));
    CHECK(lq_tcg_arm_core_dispose(&core)==-EBUSY);object_unref(OBJECT(irq));
    memory_region_ref(&graph_system->dwt.iomem);
    CHECK(lq_tcg_arm_core_dispose(&core)==-EBUSY);memory_region_unref(&graph_system->dwt.iomem);
    CHECK(core && graph_system->board_memory==root && !qatomic_read(&observed_free[4]));
    CHECK(lq_tcg_arm_core_dispose(&core)==0);
    CHECK(!core && qatomic_read(&observed_free[4])==1);
    CHECK(!object_property_find(OBJECT(current_machine),"core"));
    for(unsigned i=5;i<9;++i) CHECK(qatomic_read(&observed_free[i])==1);
    CHECK(lq_tcg_arm_core_dispose(&core)==0);
    CHECK(!lq_tcg_arm_runner_request_exit(&runner));
    bql_unlock();
    LqTcgArmRunResult result, before;
    memset(&result,0xa5,sizeof(result));before=result;
    CHECK(lq_tcg_arm_run_resolved(&runner,1,__real_tcg_cpu_exec,&result)==-EINVAL);
    CHECK(!memcmp(&result,&before,sizeof(result)));bql_lock();
    graph_system=NULL;
    printf("ARM core graph: containerFreed=1 clocksFreed=3 irqFreed=1 retainedView=refused externalPins=refused slot=cleared backing=caller\n");
    check_caller_backing();
}

static void check_as_retirement(CPUState *cpu)
{
    CHECK(!lq_tcg_arm_core_address_spaces_reclaimed(core));
    CHECK(!lq_tcg_arm_core_address_spaces_reclaimed(NULL));
    CHECK(lq_tcg_arm_core_retire_address_spaces(NULL)==-EINVAL);
    qatomic_set(&watched_free[0],(uintptr_t)cpu->cpu_ases);
    qatomic_set(&watched_free[1],(uintptr_t)cpu->as);
    reader_space=cpu->as;
    CHECK(reader_space && cpu->cpu_ases && cpu->cpu_ases_count==1);
    async_run_on_cpu(cpu,queued_work,RUN_ON_CPU_NULL);
    CHECK(lq_tcg_arm_core_retire_address_spaces(core)==-EBUSY);
    CHECK(cpu->as==reader_space && !qatomic_read(&observed_free[0]));
    process_queued_cpu_work(cpu);
    CHECK(queued_probe==2 && cpu_work_list_empty(cpu));
    qemu_sem_init(&reader_ready,0);qemu_sem_init(&reader_inspect,0);
    qemu_sem_init(&reader_checked,0);qemu_sem_init(&reader_release,0);
    QemuThread reader;
    qemu_thread_create(&reader,"core-as-reader",held_as_reader,NULL,QEMU_THREAD_JOINABLE);
    qemu_sem_wait(&reader_ready);
    CHECK(lq_tcg_arm_core_retire_address_spaces(core)==0);
    CHECK(!cpu->as && !cpu->cpu_ases && !cpu->cpu_ases_count);
    CHECK(cpu_work_list_empty(cpu) && qatomic_read(&observed_free[0])==1);
    CHECK(!qatomic_read(&observed_free[1]));
    CHECK(!lq_tcg_arm_core_address_spaces_reclaimed(core));
    qemu_sem_post(&reader_inspect);qemu_sem_wait(&reader_checked);
    CHECK(!lq_tcg_arm_core_address_spaces_reclaimed(core));
    qemu_sem_post(&reader_release);
    bql_unlock();qemu_thread_join(&reader);drain_call_rcu();bql_lock();
    CHECK(lq_tcg_arm_core_address_spaces_reclaimed(core));
    CHECK(qatomic_read(&observed_free[1])==1);
    CHECK(first_cpu==cpu && qdev_is_realized(DEVICE(cpu)) && cpu->tb_jmp_cache);
    CHECK(lq_tcg_arm_core_retire_address_spaces(core)==0);
    CHECK(lq_tcg_arm_core_quiesce_devices(core,&runner)==0);
    qemu_sem_destroy(&reader_ready);qemu_sem_destroy(&reader_inspect);
    qemu_sem_destroy(&reader_checked);qemu_sem_destroy(&reader_release);
    printf("ARM core AS: spaces=1 slotsFreed=1 storageFreed=1 heldReader=1 reclaimed=1 cpu=retained\n");
}

static void write32(CPUState *cpu, uint32_t address, uint32_t value)
{
    uint8_t bytes[4];stl_le_p(bytes,value);
    CHECK(address_space_write(cpu_get_address_space(cpu,0),address,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
}
static void access_time(uint64_t cycle, bool write)
{
    uint64_t expected = write ? 3 : 4;
    CHECK(cycle==expected);
    uint64_t absolute = (phase==2 ? 9 : 0) + cycle + 1;
    int64_t now = icount_cpu_time_ns(current_cpu);
    CHECK(now==origin+(int64_t)((absolute*model_period_ps+(restore_state && phase==2?state_shift_ps:0))/1000));
    printf("ARM core MMIO: phase=%u write=%u cycle=%" PRIu64 " ns=%" PRId64 "\n",phase,write,cycle,now-origin);
}
static uint32_t read_host(void *o, uint32_t address, unsigned size, uint64_t cycle, LqMmioResult *result)
{
    if(run_transaction) {
        LqTcgArmRunResult untouched,before;memset(&untouched,0xa5,sizeof(untouched));before=untouched;
        unsigned prepared=pair_prepares,finished=pair_finishes;
        CHECK(lq_tcg_arm_run_slice(&runner,1,slice_never,&untouched)==-EINVAL);
        CHECK(!memcmp(&untouched,&before,sizeof(before)) && pair_prepares==prepared && pair_finishes==finished);
    }
    CHECK(address==0x40000000 && size==4);access_time(cycle,false);++reads;return 99;
}
static void write_host(void *o, uint32_t address, uint32_t value, unsigned size, uint64_t cycle, LqMmioResult *result)
{
    if(restore_cpu) CHECK(lq_tcg_arm_restore_cpu(&runner,NULL,0)==-EINVAL);
    if (retire_devices) CHECK(lq_tcg_arm_core_quiesce_devices(core,&runner)==-EBUSY);
    CHECK(address==0x40000000 && size==4 && value==42);access_time(cycle,true);++writes;
}
static void queued_work(CPUState *cpu, run_on_cpu_data data)
{
    CHECK(current_cpu==cpu && qemu_cpu_is_self(cpu) && bql_locked());
    ++queued_probe;
}
#include "tcg-arm-restore-cpu-test.inc"
#include "tcg-arm-bound-snapshot-test.inc"
#include "tcg-arm-restore-state-test.inc"
#include "tcg-arm-restore-core-test.inc"
#include "tcg-arm-chip-config-test.inc"
static void *foreign_quiesce(void *opaque)
{
    bql_lock();
    CHECK(lq_tcg_arm_core_quiesce_devices(core,&runner)==-EPERM);
    if (retire_address_spaces) CHECK(lq_tcg_arm_core_retire_address_spaces(core)==-EPERM);
    bql_unlock();
    return NULL;
}
static void check_quiesce(CPUState *cpu)
{
    ARMv7MState *system=ARMV7M(OBJECT(ARM_CPU(cpu)->env.nvic)->parent);
    if (dispose_graph) {
        graph_system=system;graph_view=address_space_get_flatview(cpu->as);CHECK(graph_view);
    }
    if(owned_mappings) {
        CHECK(owned_map.registered && lq_tcg_arm_map_bound(&io));
        CHECK(!lq_tcg_arm_map_reclaimed(&map_retirement));
        CHECK(lq_tcg_arm_map_destroy_tracked(&owned_map,&map_retirement)==0);
        CHECK(!lq_tcg_arm_map_reclaimed(&map_retirement));
        CHECK(!owned_map.registered && !lq_tcg_arm_map_bound(&io));
        CHECK(!qatomic_read(&observed_free[9]) && !qatomic_read(&observed_free[10]));
        for(unsigned i=16;i<19;++i) CHECK(!qatomic_read(&observed_free[i]));
    }
    SysTickState *systick=&system->systick[M_REG_NS];
    DeviceState *devices[]={DEVICE(systick),DEVICE(&system->dwt),DEVICE(&system->nvic),DEVICE(system)};
    unsigned cpu_states=lqemu_vmstate_opaque_entries(cpu), device_states=0;
    for (unsigned i=0;i<G_N_ELEMENTS(devices);++i) {
        CHECK(qdev_is_realized(devices[i]) && devices[i]->parent_bus);
        device_states+=lqemu_vmstate_opaque_entries(devices[i]);
    }
    CHECK(device_states==4 && cpu_states>0);
    if (retire_address_spaces) CHECK(lq_tcg_arm_core_retire_address_spaces(core)==-EBUSY);
    CHECK(lq_tcg_arm_core_quiesce_devices(NULL,&runner)==-EINVAL);
    bql_unlock();
    CHECK(lq_tcg_arm_core_quiesce_devices(core,&runner)==-EINVAL);
    if (retire_address_spaces) CHECK(lq_tcg_arm_core_retire_address_spaces(core)==-EINVAL);
    QemuThread foreign;
    qemu_thread_create(&foreign,"core-retire-foreign",foreign_quiesce,NULL,QEMU_THREAD_JOINABLE);
    qemu_thread_join(&foreign);
    bql_lock();
    CHECK(lq_tcg_arm_core_cpu(core)==cpu && io.cpu==cpu);
    async_run_on_cpu(cpu,queued_work,RUN_ON_CPU_NULL);
    CHECK(lq_tcg_arm_core_quiesce_devices(core,&runner)==-EBUSY && !queued_probe);
    process_queued_cpu_work(cpu);
    CHECK(queued_probe==1 && cpu_work_list_empty(cpu));
    if (seed_debug_points) {
        for (unsigned i=0;i<3;++i) {
            int flags=i==0?BP_GDB:i==1?BP_CPU:0;
            CPUBreakpoint *bp;CPUWatchpoint *wp;
            CHECK(cpu_breakpoint_insert(cpu,0x100+i*2,flags,&bp)==0);
            CHECK(cpu_watchpoint_insert(cpu,0x20000000+i*4,4,flags|BP_MEM_ACCESS,&wp)==0);
            if(i==1) lqemu_cpu_debug_seed_target_aliases(cpu,bp,wp);
            cpu->watchpoint_hit=wp;
        }
        process_queued_cpu_work(cpu);
        CHECK(lqemu_cpu_debug_target_aliases(cpu,false)>0);
    }
    /* Arm an actual future native timer and DWT, rather than merely checking
     * an already-idle device's cleanup fields. */
    write32(cpu,0xe000edfc,1u<<24);write32(cpu,0xe0001000,1);
    write32(cpu,0xe000e014,15);write32(cpu,0xe000e010,7);
    if(restore_core) CHECK(core_route.timer && core_queue.count==1);
    else CHECK(qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL)>=0);
    CHECK(lq_tcg_arm_core_quiesce_devices(core,&runner)==-EBUSY);
    CHECK(systick->ptimer && qdev_is_realized(DEVICE(systick)) && io.cpu==cpu);
    CHECK(lq_tcg_exit_gate_close(&runner.exit_gate));
    if(owned_mappings) {
        /* A registered empty map still retains the IO/CPU in owner TLS. */
        CHECK(lq_tcg_arm_map_init(&owned_map,&io)==0);
        CHECK(lq_tcg_arm_core_quiesce_devices(core,&runner)==-EBUSY);
        CHECK(io.cpu==cpu && systick->ptimer && qdev_is_realized(DEVICE(systick)));
        CHECK(lq_tcg_arm_map_destroy_tracked(&owned_map,&empty_map_retirement)==0 && !lq_tcg_arm_map_bound(&io));
        CHECK(lq_tcg_arm_map_init(&owned_map,&io)==0);
        CHECK(lq_tcg_arm_map_destroy_tracked(&owned_map,&empty_map_retirement)==-EBUSY);
        CHECK(lq_tcg_arm_map_destroy(&owned_map)==0);
    }
    if(restore_state) {
        CHECK(lq_tcg_clock_hold_native_warp(cpu,true)==0);
        CHECK(lq_tcg_arm_core_quiesce_devices(core,&runner)==-EBUSY);
        CHECK(lq_tcg_clock_hold_native_warp(cpu,false)==0);
    }
    CHECK(lq_tcg_arm_core_quiesce_devices(core,&runner)==0);
    if(run_transaction)CHECK(!lq_tcg_exit_gate_is_open(&runner.exit_gate));
    CHECK(!(cpu->interrupt_request&CPU_INTERRUPT_HARD) && !(ARM_CPU(cpu)->env.irq_line_state&CPU_INTERRUPT_HARD));
    CHECK(!lq_tcg_arm_core_cpu(core) && !io.cpu && !systick->ptimer);
    if(restore_core) CHECK(!core_route.timer && !core_queue.count && !core_queue.reserved);
    CHECK(qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL)<0);
    CHECK(!system->dwt.cpuclk->callback);
    CHECK(!systick->cpuclk->callback && !systick->refclk->callback);
    CHECK(!systick->irq && !system->nvic.excpout);
    CHECK(QTAILQ_EMPTY(&system->container.subregions) && cpu_work_list_empty(cpu));
    if (retire_cpu) CHECK(QTAILQ_EMPTY(&cpu->breakpoints) && QTAILQ_EMPTY(&cpu->watchpoints) &&
                          !cpu->watchpoint_hit && lqemu_cpu_debug_target_aliases(cpu,false)==0);
    const uint32_t removed[]={0,0x20000000,0x40000000,0xe000e100,0xe000e010,0xe0001000,0xe000edfc};
    for (unsigned i=0;i<G_N_ELEMENTS(removed);++i) {
        uint8_t bytes[4];
        CHECK(address_space_read(cpu_get_address_space(cpu,0),removed[i],MEMTXATTRS_UNSPECIFIED,bytes,4)!=MEMTX_OK);
    }
    for (unsigned i=0;i<G_N_ELEMENTS(devices);++i) {
        CHECK(!qdev_is_realized(devices[i]) && !devices[i]->parent_bus && !OBJECT(devices[i])->parent);
        CHECK(lqemu_vmstate_opaque_entries(devices[i])==0);
    }
    uint32_t count=system->dwt.count;
    clock_set_hz(lq_tcg_arm_core_clock(core),8000000);
    clock_propagate(lq_tcg_arm_core_clock(core));
    CHECK(system->dwt.count==count && !systick->ptimer);
    qemu_devices_reset(RESET_TYPE_COLD);
    CHECK(!systick->ptimer && !qdev_is_realized(DEVICE(systick)));
    CHECK(first_cpu==cpu && qdev_is_realized(DEVICE(cpu)) && cpu->as && cpu->cpu_ases);
    CHECK(lqemu_vmstate_opaque_entries(cpu)==cpu_states);
    for (unsigned i=0;i<10000;++i) CHECK(!lq_tcg_arm_runner_request_exit(&runner));
    CHECK(lq_tcg_arm_core_quiesce_devices(core,&runner)==0);
    LqTcgArmRunner other={0};
    CHECK(lq_tcg_arm_core_quiesce_devices(core,&other)==-EINVAL);
    bql_unlock();
    LqTcgArmRunResult result, before;
    memset(&result,0xa5,sizeof(result));before=result;
    CHECK(lq_tcg_arm_run_resolved(&runner,1,__real_tcg_cpu_exec,&result)==-EINVAL);
    CHECK(!memcmp(&result,&before,sizeof(result)));
    bql_lock();
    if (retire_address_spaces) check_as_retirement(cpu);
    printf("ARM core devices: registrations=%u retired=4 timer=cancelled clocks=3 irq=2 overlays=6 late=10000 cpu=retained\n",device_states);
}
extern const MemoryRegionOps __real_lq_tcg_host_region_ops;
MemoryRegionOps __wrap_lq_tcg_host_region_ops;
static void slice_mmio_context(void *opaque,hwaddr offset,unsigned size)
{
    if(!run_transaction)return;
    LqTcgHostRegion *region=opaque;LqTcgHostIo *host=region->io;CPUState *cpu=host->cpu;
    fprintf(stderr,"ARM slice MMIO context: offset=%" PRIu64 " size=%u active=%d owner=%d running=%d canIo=%d access=%u cycles=%" PRIu64 " granted=%" PRIu64 " budget=%" PRId64 " low=%u extra=%" PRId64 "\n",
        (uint64_t)offset,size,host->active,current_cpu==cpu && qemu_cpu_is_self(cpu),
        cpu->running,cpu->neg.can_do_io,region->access,host->cycles,host->granted,
        cpu->icount_budget,cpu->neg.icount_decr.u16.low,cpu->icount_extra);
}
static MemTxResult slice_mmio_read(void *opaque,hwaddr offset,uint64_t *value,unsigned size,MemTxAttrs attrs)
{
    slice_mmio_context(opaque,offset,size);
    return __real_lq_tcg_host_region_ops.read_with_attrs(opaque,offset,value,size,attrs);
}
static MemTxResult slice_mmio_write(void *opaque,hwaddr offset,uint64_t value,unsigned size,MemTxAttrs attrs)
{
    slice_mmio_context(opaque,offset,size);
    return __real_lq_tcg_host_region_ops.write_with_attrs(opaque,offset,value,size,attrs);
}
#include "tcg-arm-instance-test.inc"
#include "tcg-arm-empty-runtime-test.inc"
#include "tcg-arm-instance-ops-test.inc"
#include "tcg-arm-runtime-test.inc"
#include "tcg-arm-engine-test.inc"
static void board_init(MachineState *machine)
{
    if(empty_runtime_mode){empty_runtime_board(machine);return;}
    __wrap_lq_tcg_host_region_ops=__real_lq_tcg_host_region_ops;
    __wrap_lq_tcg_host_region_ops.read_with_attrs=slice_mmio_read;
    __wrap_lq_tcg_host_region_ops.write_with_attrs=slice_mmio_write;
    if(instance_mode) {instance_board(machine);return;}
    CHECK(!first_cpu && bql_locked());
    LqTcgArmCoreConfig cfg={"cortex-m4f",16000000,96,4};
    if(chip_config) chip_profile_plan(&cfg);
    Error *error=NULL;
    LqTcgArmCore *fresh=lq_tcg_arm_core_new(OBJECT(machine),"rejected",&error);
    CHECK(fresh && !error && !lq_tcg_arm_core_cpu(fresh));
    CHECK(!lq_tcg_arm_core_new(OBJECT(machine),"rejected",&error) && error);
    error_free(error);error=NULL;
    if(chip_config) chip_profile_refusals(fresh);
    for (unsigned i=0;i<5;++i) {
        LqTcgArmCoreConfig invalid=cfg;
        if(i==0) invalid.model="unknown";
        if(i==1) invalid.clock_hz=0;
        if(i==2) invalid.clock_hz=UINT64_MAX;
        if(i==3) invalid.external_irqs=UINT_MAX;
        if(i==4) invalid.priority_bits=2;
        CHECK(lq_tcg_arm_core_realize(fresh,&invalid,&error)<0);
        CHECK(error && !first_cpu && !lq_tcg_arm_core_cpu(fresh));
        error_free(error);error=NULL;
    }
    CHECK(lq_tcg_arm_core_discard_unrealized(fresh)==0);
    CHECK(!object_property_find(OBJECT(machine),"rejected"));
    core=lq_tcg_arm_core_new(OBJECT(machine),"core",&error);CHECK(core && !error);
    flash_data=g_malloc0(4096);ram_data=g_malloc0(128*1024);
    stl_le_p(flash_data,0x2001f000);stl_le_p(flash_data+4,0x101);
    stl_le_p(flash_data+64,0x201);
    const uint8_t code[]={41,0x20,1,0x30,4,0x49,8,0x60,0x0a,0x68,0x30,0xbf,1,0x34,0xfe,0xe7};
    const uint8_t handler[]={1,0x35,0x70,0x47};
    memcpy(flash_data+0x100,code,sizeof(code));memcpy(flash_data+0x200,handler,sizeof(handler));
    stl_le_p(flash_data+0x118,0x40000000);
    if(!owned_mappings) {
        memory_region_init_ram_ptr(&flash,OBJECT(machine),"core.flash",4096,flash_data);
        memory_region_set_readonly(&flash,true);
        memory_region_init_ram_ptr(&ram,OBJECT(machine),"core.ram",128*1024,ram_data);
        memory_region_add_subregion(lq_tcg_arm_core_memory(core),0,&flash);
        memory_region_add_subregion(lq_tcg_arm_core_memory(core),0x20000000,&ram);
        CHECK(lq_tcg_arm_core_discard_unrealized(core)==-EBUSY);
    }
    if(chip_config) CHECK(lq_tcg_arm_core_realize_image(core,chip_profile_image,sizeof(chip_profile_image),&error)==0 && !error);
    else CHECK(lq_tcg_arm_core_realize(core,&cfg,&error)==0 && !error);
    CPUState *cpu=lq_tcg_arm_core_cpu(core);
    CHECK(cpu && first_cpu==cpu && !CPU_NEXT(cpu));
    CHECK(!strcmp(object_get_typename(OBJECT(cpu)),ARM_CPU_TYPE_NAME("cortex-m4")));
    uint64_t expected_hz=chip_config ? chip_expected.reset_hz : cfg.clock_hz;
    unsigned expected_irqs=chip_config ? chip_expected.external_irqs : cfg.external_irqs;
    unsigned expected_priority=chip_config ? chip_expected.priority_bits : cfg.priority_bits;
    CHECK(clock_get_hz(lq_tcg_arm_core_clock(core))==expected_hz);
    CHECK(ARM_CPU(cpu)->env.nvic->num_irq==expected_irqs+16 && ARM_CPU(cpu)->env.nvic->num_prio_bits==expected_priority);
    if(chip_config) printf("ARM core chip profile: format=3 hz=%" PRIu64 " irqs=%u priority=%u board=0\n",expected_hz,expected_irqs,expected_priority);
    CHECK(ARM_CPU(cpu)->env.regs[15]==(owned_mappings?0:0x100) &&
          ARM_CPU(cpu)->env.regs[13]==(owned_mappings?0:0x2001f000));
    CHECK(lq_tcg_arm_core_discard_unrealized(core)==-EBUSY);
    CHECK(lq_tcg_arm_core_realize(core,&cfg,&error)==-EBUSY);
    LqTcgArmCore *extra=lq_tcg_arm_core_new(OBJECT(machine),"extra",&error);CHECK(extra && !error);
    CHECK(lq_tcg_arm_core_realize(extra,&cfg,&error)==-EBUSY && error);
    error_free(error);error=NULL;
    CHECK(lq_tcg_arm_core_discard_unrealized(extra)==0 && first_cpu==cpu);
}
static void machine_class_init(ObjectClass *klass, void *data)
{
    MachineClass *mc=MACHINE_CLASS(klass);
    mc->desc="LQEMU owned ARM core construction probe";mc->init=board_init;
    mc->max_cpus=1;mc->default_cpus=1;mc->default_ram_size=0;
    mc->default_cpu_type=ARM_CPU_TYPE_NAME("cortex-m4");
}
static void register_machine(void)
{
    static const TypeInfo info={.name=MACHINE_TYPE_NAME("lqemu-core-probe"),.parent=TYPE_MACHINE,
                              .class_init=machine_class_init};
    type_register_static(&info);
}
type_init(register_machine)

static int core_exec_test(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    CHECK(cpu==lq_tcg_arm_core_cpu(core) && ++calls<16);
    bql_lock();
    if(!initialized) {
        LqCpuHost host={NULL,read_host,write_host};
        CHECK(lq_tcg_host_io_init(&io,cpu,&host));CHECK(lq_tcg_arm_runner_init(&runner,&io)==0);
        if(owned_mappings) {
            CHECK(lq_tcg_arm_map_init(&owned_map,&io)==0 && lq_tcg_arm_map_bound(&io));
            CHECK(lq_tcg_arm_map_add(&owned_map,0,4096,flash_data,5)==0);
            CHECK(lq_tcg_arm_map_add(&owned_map,0x20000000,128*1024,ram_data,7)==0);
            CHECK(lq_tcg_arm_map_add(&owned_map,0x40000000,4,NULL,3)==0);
            CHECK(lq_tcg_arm_map_add(&owned_map,0xe000e100,4,NULL,3)==-EEXIST);
            CHECK(lq_tcg_arm_map_add(&owned_map,0,4,ram_data,3)==-EEXIST);
            CHECK(lq_tcg_arm_map_add(&owned_map,0x40001000,4,NULL,7)==-EINVAL);
            const uint32_t bases[]={0,0x20000000,0x40000000};
            for(unsigned i=0;i<3;++i) {
                MemoryRegionSection section=memory_region_find(owned_map.root,bases[i],4);
                CHECK(section.mr && section.mr->owner);
                qatomic_set(&watched_free[16+i],(uintptr_t)section.mr->owner);
                if(i==1) {pinned_mapping=section.mr->owner;object_ref(pinned_mapping);}
                if(i<2) {CHECK(section.mr->ram_block);qatomic_set(&watched_free[9+i],(uintptr_t)section.mr->ram_block);}
                memory_region_unref(section.mr);
            }
            qatomic_set(&watched_free[11],(uintptr_t)flash_data);
            qatomic_set(&watched_free[12],(uintptr_t)ram_data);
            CHECK(lq_tcg_arm_reset(&runner,LQ_RESET_POWER)==0);
            CHECK(ARM_CPU(cpu)->env.regs[15]==0x100 && ARM_CPU(cpu)->env.regs[13]==0x2001f000);
        } else {
            CHECK(lq_tcg_host_region_init(&host_region,&io,0x40000000,4,3));
            memory_region_init_io(&mmio,OBJECT(current_machine),&lq_tcg_host_region_ops,&host_region,"core.mmio",4);
            memory_region_add_subregion(lq_tcg_arm_core_memory(core),0x40000000,&mmio);
        }
        origin=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        initialized=true;
        if(run_transaction) {bql_unlock();slice_entry_checks(cpu);bql_lock();}
        if(owned_mappings) {bql_unlock();return EXCP_INTERRUPT;}
    }
    uint64_t run_limit=phase==1?(restore_cpu || restore_state?1:3-delivered):64;
    if(restore_core) run_limit=core_budget(cpu,run_limit);
    bql_unlock();
    LqTcgArmRunResult answer;
    CHECK((run_transaction?checked_slice(run_limit,__real_tcg_cpu_exec,&answer):
           lq_tcg_arm_run_resolved(&runner,run_limit,__real_tcg_cpu_exec,&answer))==0);
    if(run_transaction && answer.result.stop==LQ_STOP_SLEEP) {
        LqTcgArmRunResult zero;
        CHECK(checked_slice(0,slice_never,&zero)==0 && zero.has_stop &&
              zero.result.stop==LQ_STOP_SLEEP && !zero.result.cycles && !zero.result.instructions);
        puts("ARM slice sleeping: zero=1 balanced=1");
    }
    bql_lock();
    if(restore_core) sync_core_queue(cpu);
    CPUARMState *env=&ARM_CPU(cpu)->env;
    delivered+=answer.result.instructions;total_guest+=answer.result.instructions;
    fprintf(stderr,"ARM core slice: phase=%u stop=%u cycles=%" PRIu64 " instructions=%" PRIu64 " total=%" PRIu64 " pc=%u\n",
            phase,answer.result.stop,answer.result.cycles,answer.result.instructions,delivered,env->regs[15]);
    CHECK(delivered<=(phase==1?3:6));
    if(delivered<(phase==1?3:6)) {
        CHECK((answer.result.stop==LQ_STOP_EXIT || ((restore_cpu || restore_state) && phase==1 && answer.result.stop==LQ_STOP_BUDGET)) && answer.result.cycles==answer.result.instructions);
        CHECK(io.cycles==(phase==1?6:0)+delivered);
        if(restore_cpu && answer.result.instructions) check_cpu_restore(cpu);
        if(restore_state && phase==1 && answer.result.instructions) {
            if(restore_core) advance_core_restore(cpu);else advance_state_restore(cpu);
        }
        bql_unlock();return answer.native.exception;
    }
    if(restore_cpu) check_cpu_restore(cpu);
    if(phase==0 || phase==2) {
        CHECK(answer.result.stop==LQ_STOP_SLEEP && delivered==6 && io.cycles==6);
        CHECK(env->regs[0]==42 && env->regs[2]==99 && env->regs[4]==0 && env->regs[5]==0);
        CHECK(env->regs[15]==0x10c && cpu->halted);
        if(phase==0) {
            if(restore_state) { if(restore_core) prepare_core_restore(cpu);else prepare_state_restore(cpu); }
            write32(cpu,0xe000e100,1);
            CHECK(lq_tcg_arm_set_irq(cpu,0,true));CHECK(lq_tcg_arm_set_irq(cpu,0,false));
        } else {
            CHECK(reads==2 && writes==2);
            CHECK(total_guest==(restore_core?16:restore_state?17:15));
            if(restore_state) { if(restore_core) finish_core_restore(cpu);else finish_state_restore(cpu); }
            if(restore_cpu) {CHECK(restored_states==5 && rejected_restores==45 && !native_load_calls);puts("ARM core CPU restore suite: states=5 rejected=45 nativeLoads=0 resumed=1");}
            if (retire_devices) check_quiesce(cpu);
            else {CHECK(lq_tcg_exit_gate_close(&runner.exit_gate));CHECK(lq_tcg_exit_gate_detach(&runner.exit_gate));}
            CHECK(lq_tcg_arm_core_discard_unrealized(core)==-EBUSY);
            done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
        }
    } else {
        CHECK(delivered==3 && io.cycles==9);
        CHECK(env->regs[4]==1 && env->regs[5]==1 && env->regs[15]==0x10e && env->v7m.exception==0);
        ram_data[0]=0xa5;
        CHECK(lq_tcg_arm_reset(&runner,LQ_RESET_POWER)==0);
        CHECK(io.cycles==0 && ram_data[0]==0xa5 && env->regs[15]==0x100);
    }
    ++phase;delivered=0;bql_unlock();return EXCP_INTERRUPT;
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(public_engine_mode) {
        if(public_force_service){public_force_service=false;return 0x6f6f;}
        return __real_tcg_cpu_exec(cpu);
    }
    if(instance_mode) {
        icount_process_data(cpu);int result=instance_execute(cpu);
        CHECK(!cpu->icount_budget && !cpu->icount_extra && !cpu->neg.icount_decr.u16.low);
        icount_prepare_for_run(cpu,INT64_MAX);return result;
    }
    if(!run_transaction)return core_exec_test(cpu);
    // The native loop prepared its own pair before entering this probe.
    // Close it, test the independent transaction, then restore the loop's
    // expected empty pair. Only the independent pair executes instructions.
    icount_process_data(cpu);
    int result=core_exec_test(cpu);
    CHECK(!cpu->icount_budget && !cpu->icount_extra && !cpu->neg.icount_decr.u16.low);
    icount_prepare_for_run(cpu,INT64_MAX);
    return result;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();CHECK(done);qemu_cleanup(status);
    if(run_transaction)printf("ARM owned slices: count=%u balanced=1 guest=%" PRIu64 "\n",owned_slices,total_guest);
    printf("ARM core: checks=%u constructed=1 legacy-board=0 rejected=5 guest=%u mmio=4 irq=1 reset=1 retained=%u\n",checks,restore_core?16:restore_state?17:15,!retire_cpu);
    return status;
}
int (*qemu_main)(void)=qemu_default_main;
static void owner_wake(void *opaque) { }
static void WINAPI fiber_entry(void *argument)
{
    lqemu_inproc_vcpu_main(argument);
    fiber_returned=true;
    SwitchToFiber(host_fiber);
    abort(); /* A returned owner must never be resumed. */
}
static void *machine_io(void *opaque)
{
    MainArguments *arguments=opaque;
    lqemu_rcu_attach_main();
    qemu_init(arguments->argc,arguments->argv);
    CHECK(core && first_cpu && bql_locked());
    if (release_runtime) {
        CHECK(lqemu_inproc_negotiate_stop_protocol()==2);
        LqTcgRuntimeShutdown unchanged={0};
        CHECK(lq_tcg_runtime_shutdown(&unchanged)==-EBUSY);
        CHECK(!unchanged.callbacks_joined && !unchanged.code_bytes && !unchanged.context_bytes);
    }
    io_thread_id=qemu_get_thread_id();
    vm_start();
    bql_unlock();qemu_sem_post(&machine_ready);
    /* No external IO producers in this minimal machine. Its core devices
     * are explicitly quiesced by the owner before the owner exits. */
    qemu_sem_wait(&owner_finished);bql_lock();
    CHECK(done && (release_runtime ? lqemu_inproc_vcpu_quiescent() : lqemu_inproc_vcpu_exited()));
    if(release_runtime) lqemu_inproc_io_cleanup_begin();
    qemu_cleanup(0);
    if(release_runtime) {
        qemu_sem_post(&cleanup_ready);
        lqemu_inproc_io_cleanup_done();
    }
    bql_unlock();
    if(release_runtime) {
        qemu_sem_wait(&graph_finished);bql_lock();
        CHECK(!core && !first_cpu && !current_cpu && lqemu_inproc_io_cleanup_synchronized());
        MEMORY_BASIC_INFORMATION before,after;
        CHECK(VirtualQuery(watched_code,&before,sizeof(before))==sizeof(before));
        CHECK(before.State==MEM_COMMIT);
        LqTcgRuntimeShutdown result={0},repeated={0};
        /* Even a quiescent foreign reader must block the irreversible join. */
        QemuThread reader;qemu_sem_init(&reader_ready,0);qemu_sem_init(&reader_release,0);
        qemu_thread_create(&reader,"runtime-reader",quiescent_runtime_reader,NULL,QEMU_THREAD_JOINABLE);
        qemu_sem_wait(&reader_ready);
        CHECK(lq_tcg_runtime_shutdown(&result)==-EBUSY && !result.callbacks_joined);
        qemu_sem_post(&reader_release);bql_unlock();qemu_thread_join(&reader);bql_lock();
        qemu_sem_destroy(&reader_ready);qemu_sem_destroy(&reader_release);
        CHECK(lq_tcg_runtime_shutdown(NULL)==-EINVAL);
        bql_unlock();CHECK(lq_tcg_runtime_shutdown(&result)==-EBUSY);bql_lock();
        g_setenv("LASECSIMUL_LQEMU_RCU_STOP","0",true);
        CHECK(lq_tcg_runtime_shutdown(&result)==-ENOTSUP && !result.callbacks_joined);
        g_setenv("LASECSIMUL_LQEMU_RCU_STOP","1",true);
        CHECK(lq_tcg_runtime_shutdown(&result)==0);
        CHECK(qatomic_read(&callback_joins)==1);
        CHECK(result.callbacks_joined && result.code_bytes && result.context_bytes);
        CHECK(VirtualQuery(watched_code,&after,sizeof(after))==sizeof(after) && after.State==MEM_FREE);
        CHECK(!tcg_qemu_tb_exec && !tcg_ctx);
        CHECK(qatomic_read(&observed_free[13])==1 && qatomic_read(&observed_free[14])==(owner_pool_present?1:0) && qatomic_read(&observed_free[15])==1);
        CHECK(lq_tcg_runtime_shutdown(&repeated)==0);
        CHECK(repeated.code_bytes==result.code_bytes && repeated.context_bytes==result.context_bytes);
        printf("ARM core runtime: rcuJoined=1 foreignReader=refused codeUnmapped=1 contextsReleased=1 repeated=1 codeBytes=%zu contextBytes=%zu\n",result.code_bytes,result.context_bytes);
        bql_unlock();
    }
    lqemu_rcu_detach_current();
    return NULL;
}
static int run_owner_fiber(int argc,char **argv)
{
    CHECK(retire_devices && retire_address_spaces);
    host_fiber=ConvertThreadToFiberEx(NULL,FIBER_FLAG_FLOAT_SWITCH);CHECK(host_fiber);
    lqemu_rcu_detach_current();
    qatomic_set(&watched_rcu_thread,qemu_get_thread_id());
    lqemu_inproc_set_fiber_mode(true);
    lqemu_inproc_set_host(host_fiber,owner_wake,NULL);
    qemu_sem_init(&machine_ready,0);qemu_sem_init(&owner_finished,0);
    if(release_runtime) { qemu_sem_init(&graph_finished,0);qemu_sem_init(&cleanup_ready,0); }
    MainArguments arguments={argc,argv};QemuThread io_thread;
    qemu_thread_create(&io_thread,"core-private-io",machine_io,&arguments,QEMU_THREAD_JOINABLE);
    qemu_sem_wait(&machine_ready);
    void *argument=lqemu_inproc_vcpu_arg();CHECK(argument==first_cpu);
    void *fiber=CreateFiberEx(0,0,FIBER_FLAG_FLOAT_SWITCH,fiber_entry,argument);CHECK(fiber);
    for (unsigned i=0;i<32 && !done;++i) SwitchToFiber(fiber);
    CHECK(done && !fiber_returned && !bql_locked());
    if(release_runtime) {
        watched_code=(void *)tcg_qemu_tb_exec;
        CHECK(tcg_ctx && (failed_owner_mode || tcg_ctx->pool_first) && tcg_op_defs[0].args_ct);
        owner_pool_present=tcg_ctx->pool_first!=NULL;
        qatomic_set(&watched_free[13],(uintptr_t)tcg_ctx);
        qatomic_set(&watched_free[14],(uintptr_t)tcg_ctx->pool_first);
        qatomic_set(&watched_free[15],(uintptr_t)tcg_op_defs[0].args_ct);
    }
    CHECK(!lqemu_inproc_vcpu_exited());
    CHECK(first_cpu->thread_id==qemu_get_thread_id() && first_cpu->thread_id!=io_thread_id);
    if (retire_cpu) {
        bql_lock();CHECK(lq_tcg_arm_core_retire_cpu(core)==-EBUSY);
        CHECK(lq_tcg_arm_core_release_cpu(core)==-EBUSY);bql_unlock();
    }
    lqemu_inproc_vcpu_prepare_stop();
    if(release_runtime) {
        for(unsigned i=0;i<32 && !lqemu_inproc_vcpu_quiescent();++i) SwitchToFiber(fiber);
        CHECK(lqemu_inproc_vcpu_quiescent() && !fiber_returned);
        qemu_sem_post(&owner_finished);
        qemu_sem_wait(&cleanup_ready);
        /* The I/O thread still owns BQL until its detach-condition wait;
         * acquiring it proves io_done is published before the next resume. */
        bql_lock();CHECK(!lqemu_inproc_io_cleanup_synchronized());bql_unlock();
    }
    for (unsigned i=0;i<32 && !fiber_returned;++i) SwitchToFiber(fiber);
    CHECK(fiber_returned && lqemu_inproc_vcpu_exited() && !current_cpu && !bql_locked());
    CHECK(qatomic_read(&owner_rcu_detached)==1);
    CHECK(first_cpu->stopped && !first_cpu->running);
    DeleteFiber(fiber);
    if(instance_mode)instance_finish_host();
    else if (retire_cpu) {
        bql_lock();check_cpu_retirement();
        if(dispose_graph) check_graph_disposal();
        bql_unlock();
    }
    if(release_runtime) qemu_sem_post(&graph_finished);
    else qemu_sem_post(&owner_finished);
    qemu_thread_join(&io_thread);
    if(release_runtime) { qemu_sem_destroy(&graph_finished);qemu_sem_destroy(&cleanup_ready); }
    qemu_sem_destroy(&machine_ready);qemu_sem_destroy(&owner_finished);
    printf("ARM core owner: fiberReturned=1 rcuDetached=1 separateIo=1 ioJoined=1 cpu=%s\n",retire_cpu?"released":"retained");
    if(failed_owner_mode)printf("ARM failed owner complete: checks=%u guest=0 closed=1 runtime=1\n",checks);
    else if(instance_mode)printf("ARM instance complete: checks=%u guest=%" PRIu64 " closed=1 buffers=2 runtime=1\n",checks,total_guest);
    else {
        if(run_transaction)printf("ARM owned slices: count=%u balanced=1 guest=%" PRIu64 "\n",owned_slices,total_guest);
        printf("ARM core: checks=%u constructed=1 legacy-board=0 rejected=5 guest=%u mmio=4 irq=1 reset=1 retained=%u\n",checks,restore_core?16:restore_state?17:15,!retire_cpu);
    }
    CHECK(ConvertFiberToThread());host_fiber=NULL;
    return 0;
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    const char *retire=getenv("LASECSIMUL_LQEMU_CORE_RETIRE");
    const char *transaction=getenv("LASECSIMUL_LQEMU_CORE_RUN_TRANSACTION");
    run_transaction=transaction && !strcmp(transaction,"1");
    const char *instance_option=getenv("LASECSIMUL_LQEMU_CORE_INSTANCE");
    instance_mode=instance_option && !strcmp(instance_option,"1");
    const char *empty_option=getenv("LASECSIMUL_LQEMU_CORE_EMPTY_ROLLBACK");
    empty_rollback_mode=empty_option && !strcmp(empty_option,"1");
    const char *failed_option=getenv("LASECSIMUL_LQEMU_CORE_FAILED_OWNER");
    failed_owner_mode=failed_option && !strcmp(failed_option,"1");
    const char *empty_runtime=getenv("LASECSIMUL_LQEMU_CORE_EMPTY_RUNTIME");
    empty_runtime_mode=empty_runtime && !strcmp(empty_runtime,"1");
    const char *runtime_bridge=getenv("LASECSIMUL_LQEMU_CORE_RUNTIME_BRIDGE");
    runtime_bridge_mode=runtime_bridge && !strcmp(runtime_bridge,"1");
    const char *empty_retries=getenv("LASECSIMUL_LQEMU_CORE_EMPTY_RETRIES");
    empty_runtime_retries=empty_retries && !strcmp(empty_retries,"1");
    const char *empty_started=getenv("LASECSIMUL_LQEMU_CORE_EMPTY_STARTED");
    empty_check_started=empty_started && !strcmp(empty_started,"1");
    const char *failed_stage_option=getenv("LASECSIMUL_LQEMU_CORE_FAILED_STAGE");
    failed_stage=failed_stage_option?(unsigned)strtoul(failed_stage_option,NULL,10):5;
    retire_devices=retire && !strcmp(retire,"1");
    const char *retire_as=getenv("LASECSIMUL_LQEMU_CORE_RETIRE_AS");
    retire_address_spaces=retire_as && !strcmp(retire_as,"1");
    const char *fiber=getenv("LASECSIMUL_LQEMU_CORE_OWNER_FIBER");
    owner_fiber=fiber && !strcmp(fiber,"1");
    const char *cpu=getenv("LASECSIMUL_LQEMU_CORE_RETIRE_CPU");
    retire_cpu=cpu && !strcmp(cpu,"1");
    const char *seed=getenv("LASECSIMUL_LQEMU_CORE_CPU_DEBUG_SEED");
    seed_debug_points=retire_cpu && (!seed || strcmp(seed,"0"));
    const char *graph=getenv("LASECSIMUL_LQEMU_CORE_DISPOSE_GRAPH");
    dispose_graph=graph && !strcmp(graph,"1");
    const char *runtime=getenv("LASECSIMUL_LQEMU_CORE_RELEASE_RUNTIME");
    release_runtime=runtime && !strcmp(runtime,"1");
    const char *mapping=getenv("LASECSIMUL_LQEMU_CORE_OWNED_MAPPINGS");
    owned_mappings=mapping && !strcmp(mapping,"1");
    const char *restore=getenv("LASECSIMUL_LQEMU_CORE_RESTORE_CPU");
    restore_cpu=restore && !strcmp(restore,"1");
    const char *state=getenv("LASECSIMUL_LQEMU_CORE_RESTORE_STATE");
    restore_state=state && !strcmp(state,"1");
    const char *core_restore=getenv("LASECSIMUL_LQEMU_CORE_RESTORE_CORE");
    restore_core=core_restore && !strcmp(core_restore,"1");
    const char *descriptor=getenv("LASECSIMUL_LQEMU_CORE_CHIP_CONFIG");
    chip_config=descriptor && !strcmp(descriptor,"1");
    const char *bound=getenv("LASECSIMUL_LQEMU_CORE_SNAPSHOT_BOUND");
    snapshot_bound=bound && !strcmp(bound,"1");
    const char *public_option=getenv("LASECSIMUL_LQEMU_PUBLIC_ENGINE");
    public_engine_mode=public_option && !strcmp(public_option,"1");
    if(public_engine_mode)return run_public_engine();
    if(runtime_bridge_mode)return run_runtime_bridge();
    if(empty_runtime_mode)return run_empty_runtime(argc,argv);
    if(owner_fiber) return run_owner_fiber(argc,argv);
    qemu_init(argc,argv);CHECK(core && first_cpu);vm_start();return qemu_default_main();
}
