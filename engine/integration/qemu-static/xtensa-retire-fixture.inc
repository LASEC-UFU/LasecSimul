/* Real native owner exit, delayed RCU readers and graph storage retirement.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "xtensa_retire.h"
#include "qemu/timer.h"
#include "qemu/memalign.h"
static LqTcgHostIo peer_io;
static LqTcgXtensaRunner peer_runner;
static QemuThread old_reader;
static QemuSemaphore reader_ready,reader_release;
static void *tracked_cpu[2],*tracked_core[2];
static ObjectFree *cpu_free[2],*core_free[2];
static unsigned cpu_freed,core_freed;
static void *tracked_cache[2],*tracked_extension[2];
static unsigned cache_freed,extension_freed;
static void retire_poll(void)
{
    CHECK(bql_locked());bql_unlock();g_usleep(1000);bql_lock();
}
void __real_qemu_vfree(void *);
void __wrap_qemu_vfree(void *);
void __wrap_qemu_vfree(void *ptr)
{
    if(ptr)for(unsigned i=0;i<2;++i) {
        if(ptr==tracked_cache[i])qatomic_inc(&cache_freed);
        if(ptr==tracked_extension[i])qatomic_inc(&extension_freed);
    }
    __real_qemu_vfree(ptr);
}
static void tracked_free(void *ptr)
{
    for(unsigned i=0;i<2;++i) {
        if(ptr==tracked_cpu[i]){++cpu_freed;cpu_free[i](ptr);return;}
        if(ptr==tracked_core[i]){++core_freed;core_free[i](ptr);return;}
    }
    abort();
}
static void *hold_old_views(void *opaque)
{
    rcu_register_thread();rcu_read_lock();
    AddressSpace *as[2],*er[2];MemoryRegion *root[2];
    for(unsigned i=0;i<2;++i) {
        CPUState *cpu=lq_tcg_xtensa_core_cpu(owned[i]);as[i]=cpu->as;
        er[i]=XTENSA_CPU(cpu)->env.address_space_er;root[i]=cpu->memory;
        CHECK(as[i] && er[i] && as[i]->name && er[i]->name);
    }
    qemu_sem_post(&reader_ready);qemu_sem_wait(&reader_release);
    for(unsigned i=0;i<2;++i)CHECK(as[i]->root==root[i] && as[i]->name && er[i]->name);
    rcu_read_unlock();rcu_unregister_thread();return NULL;
}
static void retire_fixture_begin(void)
{
    for(unsigned i=0;i<2;++i) {
        Object *cpu=OBJECT(lq_tcg_xtensa_core_cpu(owned[i])),*core=OBJECT(owned[i]);
        tracked_cpu[i]=cpu;cpu_free[i]=cpu->free;CHECK(cpu_free[i]);cpu->free=tracked_free;
        tracked_core[i]=core;core_free[i]=core->free;CHECK(core_free[i]);core->free=tracked_free;
        tracked_cache[i]=CPU(cpu)->tb_jmp_cache;CHECK(tracked_cache[i]);
        tracked_extension[i]=XTENSA_CPU(cpu)->env.ext;
    }
    qemu_sem_init(&reader_ready,0);qemu_sem_init(&reader_release,0);
    qemu_thread_create(&old_reader,"xtensa-old-views",hold_old_views,NULL,QEMU_THREAD_JOINABLE);
    qemu_sem_wait(&reader_ready);
    CHECK(lq_tcg_xtensa_owner_request_stop()==-EPERM);
#ifdef LQEMU_XTENSA_DIRECT_EXPERIMENT
    CHECK(lq_tcg_xtensa_owner_join()==-ENOTSUP);
#else
    CHECK(lq_tcg_xtensa_owner_join()==-EPERM); /* main still holds BQL */
#endif
}
static void retire_fixture_owner_locked(void)
{
    CHECK(bql_locked());CPUState *original=current_cpu;
    CHECK(lq_tcg_xtensa_owner_request_stop()==-EBUSY);
    /* Include the parked peer in owner retirement, on the same native RR
     * thread. Its IO was never exposed to guest execution. */
    unsigned selected_index=original==tracked_cpu[0]?0:1;
    unsigned order[2]={1-selected_index,selected_index};
    for(unsigned j=0;j<2;++j) {
        unsigned i=order[j];CPUState *cpu=tracked_cpu[i];CPUXtensaState *env=&XTENSA_CPU(cpu)->env;
        current_cpu=cpu;
        /* Retiring the peer's topology can queue a commit for this still-live
         * slot. Drain it on the shared owner before quiescing this CPU. */
        process_queued_cpu_work(cpu);
        LqTcgXtensaRunner *closing=&runner;
        if(cpu!=original) {
            CHECK(lq_tcg_host_io_init(&peer_io,cpu,&io.host));
            CHECK(lq_tcg_xtensa_runner_init(&peer_runner,&peer_io)==0);closing=&peer_runner;
        }
        CHECK(lq_tcg_xtensa_core_retire_as(owned[i])==-EBUSY);
        CHECK(lq_tcg_xtensa_core_retire_cpu(owned[i])==-EBUSY);
        for(unsigned t=0;t<env->config->nccompare;++t) {
            CHECK(env->ccompare[t].timer);
            timer_mod(env->ccompare[t].timer,qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)+1000000000);
        }
        CPUBreakpoint *bp=NULL;CPUWatchpoint *wp=NULL;
        CHECK(cpu_breakpoint_insert(cpu,base,BP_GDB,&bp)==0);
        CHECK(cpu_watchpoint_insert(cpu,base+0x800,4,BP_GDB|BP_MEM_READ|BP_STOP_BEFORE_ACCESS,&wp)==0);
        env->cpu_breakpoint[0]=bp;env->cpu_watchpoint[0]=wp;cpu->watchpoint_hit=wp;
        if(cpu!=original) {
            CHECK(lq_tcg_xtensa_core_quiesce(owned[i],closing)==-EBUSY);
            CHECK(env->cpu_breakpoint[0]==bp && env->cpu_watchpoint[0]==wp &&
                  timer_pending(env->ccompare[0].timer));
            CHECK(lq_tcg_exit_gate_close(&closing->exit_gate));
        }
        CHECK(lq_tcg_xtensa_core_quiesce(owned[i],closing)==0);
        CHECK(lq_tcg_xtensa_core_quiesce(owned[i],closing)==0);
        CHECK(!closing->io->cpu && !lq_tcg_xtensa_runner_request_exit(closing));
        CHECK(lq_tcg_xtensa_runner_set_irq(closing,0,true)==-EINVAL);
        CHECK(!cpu->watchpoint_hit && QTAILQ_EMPTY(&cpu->breakpoints) && QTAILQ_EMPTY(&cpu->watchpoints));
        for(unsigned t=0;t<env->config->nccompare;++t)CHECK(!env->ccompare[t].timer);
        MemoryListener foreign={.name="xtensa-test-external-listener"};
        memory_listener_register(&foreign,cpu->as);
        CHECK(lq_tcg_xtensa_core_retire_as(owned[i])==-ENOTSUP);
        CHECK(cpu->as && env->address_space_er && cpu->memory->enabled && env->system_er->enabled);
        memory_listener_unregister(&foreign);CHECK(!foreign.address_space);
        CHECK(lq_tcg_xtensa_core_retire_as(owned[i])==0);
        CHECK(lq_tcg_xtensa_core_retire_as(owned[i])==0);
        CHECK(!cpu->as && !cpu->cpu_ases && !cpu->cpu_ases_count && !env->address_space_er);
    }
    current_cpu=original;
    CHECK(lq_tcg_xtensa_owner_request_stop()==0);
    CHECK(lq_tcg_xtensa_owner_request_stop()==0);
}
#ifndef LQEMU_XTENSA_DIRECT_EXPERIMENT
static void retire_fixture_owner(void)
{
    bql_lock();retire_fixture_owner_locked();bql_unlock();
}
#endif
static void retire_fixture_host(void)
{
    CHECK(bql_locked());bql_unlock();
#ifdef LQEMU_XTENSA_DIRECT_EXPERIMENT
    CHECK(lq_tcg_xtensa_owner_join()==-ENOTSUP && !lq_tcg_xtensa_owner_joined());
#else
    CHECK(lq_tcg_xtensa_owner_join()==0);CHECK(lq_tcg_xtensa_owner_join()==0);
#endif
    bql_lock();
    CHECK(lq_tcg_xtensa_owner_retired() && !current_cpu && !cpu_freed && !core_freed);
    unsigned selected_index=tracked_cpu[0]==selected?0:1;
    CHECK(lq_tcg_xtensa_core_quiesce(owned[selected_index],&runner)==-EPERM);
    for(unsigned i=0;i<2;++i) {
        CHECK(!lq_tcg_xtensa_core_as_reclaimed(owned[i]));
        CHECK(lq_tcg_xtensa_core_retire_cpu(owned[i])==-EBUSY);
        CHECK(lq_tcg_xtensa_core_release_cpu(owned[i])==-EBUSY);
    }
#ifdef LQEMU_XTENSA_DIRECT_EXPERIMENT
    puts("XTENSA RETIRE old-reader=held early-release=refused owner=direct-drained");
#else
    puts("XTENSA RETIRE old-reader=held early-release=refused owner=joined");
#endif
    qemu_sem_post(&reader_release);bql_unlock();qemu_thread_join(&old_reader);bql_lock();
    for(unsigned retry=0;retry<1000;++retry) {
        retire_poll();
        if(lq_tcg_xtensa_core_as_reclaimed(owned[0]) && lq_tcg_xtensa_core_as_reclaimed(owned[1]))break;
    }
    for(unsigned i=0;i<2;++i) {
        CHECK(lq_tcg_xtensa_core_as_reclaimed(owned[i]));
        CHECK(lq_tcg_xtensa_core_retire_cpu(owned[i])==0);
        CHECK(lq_tcg_xtensa_core_retire_cpu(owned[i])==0);
    }
    CHECK(lq_tcg_xtensa_as_storage_freed()==4);
    CHECK(!first_cpu);
    for(unsigned retry=0;retry<1000;++retry) {
        retire_poll();
        if(lq_tcg_xtensa_core_cpu_reclaimed(owned[0]) && lq_tcg_xtensa_core_cpu_reclaimed(owned[1]))break;
    }
    for(unsigned i=0;i<2;++i) {
        CHECK(lq_tcg_xtensa_core_cpu_reclaimed(owned[i]));
        object_ref(OBJECT(tracked_cpu[i]));
        CHECK(lq_tcg_xtensa_core_release_cpu(owned[i])==-EBUSY);
        object_unref(OBJECT(tracked_cpu[i]));
        int release=-EBUSY;
        for(unsigned retry=0;retry<1000 && release==-EBUSY;++retry) {
            retire_poll();release=lq_tcg_xtensa_core_release_cpu(owned[i]);
        }
        CHECK(release==0);
        CHECK(lq_tcg_xtensa_core_release_cpu(owned[i])==0);
    }
    CHECK(cpu_freed==2 && !core_freed);
    CHECK(qatomic_read(&cache_freed)==2);
    CHECK(qatomic_read(&extension_freed)==(!strcmp(getenv("LQEMU_XTENSA_MODEL"),"esp32s3")?2:0));
    /* Backing belongs to the fixture; detach only after CPU/AS retirement.
     * Keep all region wrappers/storage until process exit. */
    CHECK(mmio.container);memory_region_del_subregion(mmio.container,&mmio);
    for(unsigned i=0;i<2;++i) {
        MemoryRegion *memory=lq_tcg_xtensa_core_memory(owned[i]);
        CHECK(lq_tcg_xtensa_core_dispose(&owned[i])==-EBUSY);
        memory_region_del_subregion(memory,&private_ram[i]);
        memory_region_del_subregion(memory,&shared_alias[i]);
    }
    for(unsigned retry=0;retry<1000 && (owned[0] || owned[1]);++retry) {
        retire_poll();
        for(unsigned i=0;i<2;++i)if(owned[i]) {
            object_ref(OBJECT(owned[i]));CHECK(lq_tcg_xtensa_core_dispose(&owned[i])==-EBUSY);
            object_unref(OBJECT(owned[i]));
            int status=lq_tcg_xtensa_core_dispose(&owned[i]);CHECK(!status || status==-EBUSY);
        }
    }
    CHECK(!owned[0] && !owned[1] && core_freed==2);
    CHECK(lq_tcg_xtensa_core_dispose(&owned[0])==0);
    Error *error=NULL;
    LqTcgXtensaCore *fresh=lq_tcg_xtensa_core_new(OBJECT(current_machine),"after-close",&error);
    CHECK(fresh && !error);
    LqTcgXtensaCoreConfig cfg={"esp32-lx6",160000000,0};
    CHECK(lq_tcg_xtensa_core_realize(fresh,&cfg,&error)==-EBUSY);
    CHECK(lq_tcg_xtensa_core_discard_unrealized(fresh)==0);
    qemu_sem_destroy(&reader_ready);qemu_sem_destroy(&reader_release);
    puts("XTENSA RETIRE cpus=0 cpuFreed=2 graphsFreed=2 timers=0 er=0 nativeRestart=refused");
    printf("XTENSA STORAGE jumpCachesFreed=%u extensionsFreed=%u\n",qatomic_read(&cache_freed),qatomic_read(&extension_freed));
    printf("XTENSA AS storageFreed=%u\n",lq_tcg_xtensa_as_storage_freed());
}
