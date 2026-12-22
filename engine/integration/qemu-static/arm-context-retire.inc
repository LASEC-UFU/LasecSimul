/* Private group lifetime proof. No runtime claim is reopened.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static bool context_member(CPUState *cpu)
{
    return cpu && (cpu==context_probe.cpu[0] || cpu==context_probe.cpu[1]);
}
bool lq_context_group_as(CPUState *cpu)
{
    LqContextProbe *s=&context_probe;
    if(!s->active || s->control==4 || !bql_locked() || s->owner!=qemu_get_thread_id() ||
       current_cpu!=cpu || !context_member(cpu) || s->made!=2 || s->booted!=3)return false;
    CPUState *at;unsigned count=0;
    CPU_FOREACH(at) {
        if(!context_member(at) || at->running || !qemu_cpu_is_self(at))return false;
        ++count;
    }
    return count==2;
}
bool lq_context_group_terminal(CPUState *cpu)
{
    LqContextProbe *s=&context_probe;
    if(!s->active || !bql_locked() || s->owner!=qemu_get_thread_id() || current_cpu ||
       !lqemu_inproc_vcpu_exited() || !lqemu_inproc_io_cleanup_synchronized() ||
       !retire_state.returned || retire_state.closed_mask!=3 || (cpu && !context_member(cpu)))return false;
    /* Only inspect live list members. The stored identities can refer to a
     * CPU already released in an earlier disposal pass; never dereference them. */
    CPUState *at;
    CPU_FOREACH(at) {
        if(!context_member(at) || at->running || !at->stopped || at->as || at->cpu_ases ||
           at->cpu_ases_count || !cpu_work_list_empty(at))return false;
    }
    return true;
}
int lq_context_group_split_threads(CPUState *cpu)
{
    if(!lq_context_group_terminal(cpu))return -EBUSY;
    CPUState *at;bool shared=false;
    for(unsigned i=0;i<2;++i) {
        LqTcgArmInstance *instance=context_probe.instance[i];
        if(!instance)continue;
        LqTcgArmInstancePhase phase=lq_tcg_arm_instance_phase(instance);
        if(phase!=LQ_ARM_INSTANCE_OWNER_CLOSED && phase!=LQ_ARM_INSTANCE_CPU_RETIRED)continue;
        at=context_probe.cpu[i];
        if(at==cpu || (at->thread!=cpu->thread && at->halt_cond!=cpu->halt_cond))continue;
        if(at->thread!=cpu->thread || at->halt_cond!=cpu->halt_cond)return -ENOTSUP;
        shared=true;
    }
    if(shared) {
        if(context_probe.control==6) {
            fprintf(stderr,"RETIRE_REFUSED stage=thread-aliases before-finalize=1\n");fflush(stderr);ExitProcess(54);
        }
        /* RR's parked owner has permanently returned. The remaining CPU
         * retains the original shared allocation. Give this retiring CPU
         * private initialized metadata so its native finalizer owns it once. */
        cpu->thread=g_new0(QemuThread,1);cpu->halt_cond=g_new0(QemuCond,1);
        qemu_cond_init(cpu->halt_cond);++retire_state.thread_splits;
    }
    return 0;
}
static void *context_retire_io(void *opaque)
{
    bql_lock();g_assert(lqemu_inproc_vcpu_quiescent());lqemu_inproc_io_cleanup_begin();
    qemu_cleanup(0);qemu_sem_post(&retire_state.cleanup_ready);lqemu_inproc_io_cleanup_done();bql_unlock();
    do {
        qemu_sem_wait(&retire_state.shutdown_request);bql_lock();
        LqTcgRuntimeShutdown progress={0};retire_state.shutdown_status=lq_tcg_runtime_shutdown(&progress);
        retire_state.code_bytes=progress.code_bytes;retire_state.context_bytes=progress.context_bytes;
        bql_unlock();qemu_sem_post(&retire_state.shutdown_ready);
    } while(retire_state.shutdown_status);
    lqemu_rcu_detach_current();return NULL;
}
static bool context_receipts(unsigned i)
{
    LqTcgArmInstance *instance=context_probe.instance[i];
    return lq_context_group_maps_ready(instance) &&
        lq_tcg_arm_core_address_spaces_reclaimed(lq_tcg_arm_instance_core(instance));
}
static void context_wait_receipts(unsigned i)
{
    for(unsigned attempt=0;attempt<3000;++attempt) {
        if(context_receipts(i))return;
        g_usleep(1000);
    }
    fprintf(stderr,"RETIRE_REFUSED stage=receipt cpu=%u\n",i);fflush(stderr);ExitProcess(52);
}
static void context_protect(unsigned i)
{
    DWORD before;
    if(!VirtualProtect(context_probe.rom[i],4096,PAGE_NOACCESS,&before) ||
       !VirtualProtect(context_probe.ram[i],4096,PAGE_NOACCESS,&before)) {
        fprintf(stderr,"RETIRE_REFUSED stage=protect\n");fflush(stderr);ExitProcess(55);
    }
}
static void context_close(unsigned i)
{
    context_check(context_select(i),"select closing context");bql_lock();
    int status=lq_tcg_arm_instance_close_owner(context_probe.instance[i]);bql_unlock();
    if(status) {
        fprintf(stderr,"RETIRE_REFUSED stage=as cpu=%u status=%d symbolic=%s\n",i,status,status==-ENOTSUP?"ENOTSUP":"other");fflush(stderr);
        ExitProcess(context_probe.control==4 && status!=-ENOTSUP?65:51);
    }
    if(lq_tcg_arm_instance_phase(context_probe.instance[i])!=LQ_ARM_INSTANCE_OWNER_CLOSED)ExitProcess(56);
    retire_state.closed_mask|=1u<<i;
    bql_lock();int again=lq_tcg_arm_instance_close_owner(context_probe.instance[i]);bql_unlock();
    context_check(again,"repeat owner close");
}
static int context_retire_finish(void)
{
    LqContextProbe *s=&context_probe;MemoryRegion *pin=NULL;
    if(s->control==5) {
        bql_lock();MemoryRegionSection section=memory_region_find(s->cpu[0]->as->root,0,4096);
        pin=section.mr;g_assert(pin);bql_unlock();
    }
    context_close(0);
    if(pin) {
        g_usleep(10000);
        if(lq_context_group_maps_ready(s->instance[0])) {
            fprintf(stderr,"RETIRE_MISMATCH external mapping pin ignored\n");fflush(stderr);ExitProcess(57);
        }
        fprintf(stdout,"RETIRE_PIN blocked=1\n");
        bql_lock();memory_region_unref(pin);bql_unlock();
    }
    context_wait_receipts(0);context_protect(0);
    fprintf(stdout,"RETIRE_CONTEXT cpu=0 phase=owner-closed receipts=1 backing=noaccess\n");
    context_check(context_select(1),"select peer after AS retirement");
    context_check(lq_tcg_arm_instance_set_reg(s->instance[1],15,11),"peer PC after AS retirement");
    LqTcgArmRunResult peer;
    for(unsigned attempt=0;;++attempt) {
        context_check(lq_tcg_arm_instance_run(s->instance[1],1,tcg_cpu_exec,&peer),"peer run after AS retirement");
        if(peer.result.instructions || peer.result.cycles)break;
        if(attempt==7 || peer.native.exception!=EXCP_INTERRUPT || peer.result.stop!=LQ_STOP_EXIT)ExitProcess(58);
    }
    context_register_check(1,19);
    if(peer.result.instructions!=1 || peer.result.cycles!=1 || lq_tcg_arm_instance_cycles(s->instance[1])!=5)ExitProcess(59);
    fprintf(stdout,"RETIRE_PEER cpu=1 instructions=1 r0=19 cycles=5\n");
    context_close(1);context_wait_receipts(1);context_protect(1);
    lqemu_inproc_vcpu_prepare_stop();
    for(unsigned attempt=0;!lqemu_inproc_vcpu_quiescent();++attempt) {
        if(attempt==1000)ExitProcess(60);
        SwitchToFiber(s->owner_fiber);
    }
    qemu_sem_post(&s->finish);qemu_sem_wait(&retire_state.cleanup_ready);bql_lock();bql_unlock();
    while(!retire_state.returned)SwitchToFiber(s->owner_fiber);
    g_assert(lqemu_inproc_vcpu_exited() && !current_cpu);
    DeleteFiber(s->owner_fiber);s->owner_fiber=NULL;
    for(unsigned attempt=0;s->instance[0] || s->instance[1];++attempt) {
        if(attempt==3000) {
            fprintf(stderr,"RETIRE_REFUSED stage=dispose remaining=%u,%u\n",!!s->instance[0],!!s->instance[1]);fflush(stderr);ExitProcess(61);
        }
        for(unsigned i=0;i<2;++i) {
            bql_lock();int status=lq_tcg_arm_instance_try_dispose(&s->instance[i]);bql_unlock();
            if(status && status!=-EAGAIN && status!=-EBUSY) {
                fprintf(stderr,"RETIRE_REFUSED stage=dispose cpu=%u status=%d\n",i,status);fflush(stderr);ExitProcess(62);
            }
        }
        if(s->instance[0] || s->instance[1])g_usleep(1000);
    }
    bql_lock();
    int repeat0=lq_tcg_arm_instance_try_dispose(&s->instance[0]);
    int repeat1=lq_tcg_arm_instance_try_dispose(&s->instance[1]);
    bql_unlock();context_check(repeat0,"repeat disposed context 0");context_check(repeat1,"repeat disposed context 1");
    bql_lock();g_assert(!first_cpu && !lq_tcg_runtime_live_graphs());bql_unlock();
    for(unsigned attempt=0;;++attempt) {
        qemu_sem_post(&retire_state.shutdown_request);qemu_sem_wait(&retire_state.shutdown_ready);
        if(!retire_state.shutdown_status)break;
        if(attempt==3000)ExitProcess(63);
        g_usleep(1000);
    }
    qemu_thread_join(&s->io);
    for(unsigned i=0;i<2;++i) {
        runtime_require(!VirtualFree(s->rom[i],0,MEM_RELEASE),"release ROM backing");
        runtime_require(!VirtualFree(s->ram[i],0,MEM_RELEASE),"release RAM backing");s->rom[i]=s->ram[i]=NULL;
    }
    if(retire_state.thread_splits!=1 || !retire_state.code_bytes || !retire_state.context_bytes)ExitProcess(64);
    qemu_sem_destroy(&s->ready);qemu_sem_destroy(&s->finish);
    qemu_sem_destroy(&retire_state.cleanup_ready);qemu_sem_destroy(&retire_state.shutdown_request);qemu_sem_destroy(&retire_state.shutdown_ready);
    /* This fixture converted the ordinary Python worker thread. */
    if(retire_state.converted)runtime_require(!ConvertFiberToThread(),"restore context host thread");
    fprintf(stdout,"RETIRE_RESULT contexts=2 handlesCleared=1 graphs=0 cpus=0 threadSplits=1 backingFreed=4 ownerExited=1 ioJoined=1 rcuJoined=1 tcgReleased=1 restart=unproven\n");fflush(stdout);
    return 0;
}
