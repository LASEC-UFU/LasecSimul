/* No CPU owner: real I/O cleanup, RCU/code/context retirement.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static bool empty_runtime_mode,empty_runtime_retries;
static void empty_runtime_board(MachineState *machine)
{
    Error *error=NULL;LqCpuHost host={NULL,instance_read,instance_write};
    LqTcgArmInstance *fresh=lq_tcg_arm_instance_new(OBJECT(machine),"empty-fresh",chip_profile_image,sizeof(chip_profile_image),&host,&error);
    CHECK(fresh && !error && lq_tcg_runtime_live_graphs()==1);
    CHECK(lq_tcg_empty_io_cleanup_begin()==-EBUSY && !lq_tcg_runtime_closing());
    qatomic_set(&watched_free[4],(uintptr_t)lq_tcg_arm_instance_core(fresh));
    qatomic_set(&watched_free[18],(uintptr_t)fresh);
    CHECK(lq_tcg_arm_instance_discard_fresh(&fresh)==0 && !fresh);
    CHECK(qatomic_read(&observed_free[4])==1 && qatomic_read(&observed_free[18])==1 && !lq_tcg_runtime_live_graphs());
    if(empty_runtime_retries)instance_empty_rollbacks(machine,&host);
    CHECK(!first_cpu && !current_cpu && !lqemu_inproc_vcpu_arg() && !lq_tcg_runtime_live_graphs());
    printf("ARM empty runtime: graphs=0 cpu=0 owner=0 retries=%u\n",empty_runtime_retries);
}
static void *empty_foreign_done(void *opaque)
{
    bql_lock();int status=lq_tcg_empty_io_cleanup_done();bql_unlock();
    return (void *)(intptr_t)status;
}
static int run_empty_runtime(int argc,char **argv)
{
    lqemu_inproc_set_fiber_mode(true);lqemu_rcu_attach_main();
    qemu_init(argc,argv);CHECK(bql_locked() && !first_cpu && !current_cpu);
    CHECK(lqemu_inproc_vcpu_exited() && !lqemu_inproc_io_cleanup_synchronized());
    CHECK(lq_tcg_empty_io_cleanup_done()==-EINVAL);
    LqTcgRuntimeShutdown unchanged={0};
    CHECK(lq_tcg_runtime_shutdown(&unchanged)==-EBUSY && !unchanged.callbacks_joined);
    bql_unlock();CHECK(lq_tcg_empty_io_cleanup_begin()==-EINVAL);bql_lock();
    CHECK(lq_tcg_empty_io_cleanup_begin()==0 && lq_tcg_runtime_closing());
    CHECK(lq_tcg_empty_io_cleanup_begin()==0);
    Error *error=NULL;LqCpuHost host={NULL,instance_read,instance_write};
    CHECK(!lq_tcg_arm_instance_new(OBJECT(current_machine),"late",chip_profile_image,sizeof(chip_profile_image),&host,&error) && error);
    error_free(error);CHECK(!lq_tcg_runtime_live_graphs());
    void *code=(void *)tcg_qemu_tb_exec;MEMORY_BASIC_INFORMATION before,after;
    CHECK(code && VirtualQuery(code,&before,sizeof(before))==sizeof(before) && before.State==MEM_COMMIT);
    qemu_cleanup(0);CHECK(bql_locked());
    QemuThread foreign;qemu_thread_create(&foreign,"empty-foreign",empty_foreign_done,NULL,QEMU_THREAD_JOINABLE);
    bql_unlock();void *foreign_result=qemu_thread_join(&foreign);bql_lock();
    CHECK((intptr_t)foreign_result==-EPERM && !lqemu_inproc_io_cleanup_synchronized());
    CHECK(lq_tcg_empty_io_cleanup_done()==0 && lqemu_inproc_io_cleanup_synchronized());
    CHECK(lq_tcg_empty_io_cleanup_done()==0);
    qemu_sem_init(&reader_ready,0);qemu_sem_init(&reader_release,0);QemuThread reader;
    qemu_thread_create(&reader,"empty-reader",quiescent_runtime_reader,NULL,QEMU_THREAD_JOINABLE);
    qemu_sem_wait(&reader_ready);
    CHECK(lq_tcg_runtime_shutdown(&unchanged)==-EBUSY && !unchanged.callbacks_joined);
    qemu_sem_post(&reader_release);bql_unlock();qemu_thread_join(&reader);bql_lock();
    qemu_sem_destroy(&reader_ready);qemu_sem_destroy(&reader_release);
    LqTcgRuntimeShutdown result={0},repeat={0};
    CHECK(lq_tcg_runtime_shutdown(&result)==0 && result.callbacks_joined && result.code_bytes && result.context_bytes);
    CHECK(qatomic_read(&callback_joins)==1 && !tcg_qemu_tb_exec && !tcg_ctx);
    CHECK(VirtualQuery(code,&after,sizeof(after))==sizeof(after) && after.State==MEM_FREE);
    CHECK(lq_tcg_runtime_shutdown(&repeat)==0 && repeat.code_bytes==result.code_bytes && repeat.context_bytes==result.context_bytes);
    CHECK(!icount_get_raw() && !instance_reads && !instance_writes);
    printf("ARM empty runtime complete: checks=%u retries=%u io=1 foreign=refused joined=1 codeFreed=1 contextsFreed=1 repeat=1 newCore=refused guest=0\n",checks,empty_runtime_retries);
    bql_unlock();lqemu_rcu_detach_current();return 0;
}
