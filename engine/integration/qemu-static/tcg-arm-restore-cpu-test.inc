/* Included by the private-core probe; native serialization is the oracle.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static unsigned restored_states, rejected_restores, native_load_calls;
static unsigned restore_work;
typedef struct RestoreForeign { const void *blob;size_t size;int status; } RestoreForeign;
static void *foreign_restore(void *opaque)
{
    RestoreForeign *work=opaque;bql_lock();
    work->status=lq_tcg_arm_restore_cpu(&runner,work->blob,work->size);
    bql_unlock();return NULL;
}
static void restore_queued(CPUState *cpu,run_on_cpu_data data)
{
    CHECK(current_cpu==cpu && qemu_cpu_is_self(cpu) && bql_locked());++restore_work;
}
int __real_vmstate_load_state(QEMUFile *,const VMStateDescription *,void *,int);
int __wrap_vmstate_load_state(QEMUFile *,const VMStateDescription *,void *,int);
int __wrap_vmstate_load_state(QEMUFile *file,const VMStateDescription *desc,void *opaque,int version)
{
    ++native_load_calls;
    return __real_vmstate_load_state(file,desc,opaque,version);
}
static uint8_t *capture_cpu_archive(size_t *size)
{
    CHECK(lq_tcg_arm_save(&runner,NULL,0,size)==0 && *size>288);
    uint8_t *blob=g_malloc(*size);size_t used=0;
    CHECK(lq_tcg_arm_save(&runner,blob,*size,&used)==0 && used==*size);
    return blob;
}
static void archive_unchanged(const uint8_t *before,size_t size)
{
    size_t actual;uint8_t *after=capture_cpu_archive(&actual);
    CHECK(actual==size && !memcmp(before,after,size));g_free(after);
}
static void reject_cpu_restore(const uint8_t *blob,size_t size,int expected,const uint8_t *before,size_t before_size)
{
    CHECK(lq_tcg_arm_restore_cpu(&runner,blob,size)==expected);
    archive_unchanged(before,before_size);++rejected_restores;
}
static void check_cpu_restore(CPUState *cpu)
{
    CPUARMState *env=&ARM_CPU(cpu)->env;
    size_t size;uint8_t *blob=capture_cpu_archive(&size),*bad=g_memdup2(blob,size);
    LqTcgArmCpuSnapshot decoded;
    CHECK(lq_tcg_arm_snapshot_cpu(&runner,blob,size,&decoded)==0);
    unsigned exception=env->v7m.exception;
    uint64_t raw=icount_get_raw();int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    LqTcgClockSample clock_before,clock_after;
    CHECK(lq_tcg_clock_capture(cpu,&clock_before)==0);
    bad[0]^=1;reject_cpu_restore(bad,size,-EBADMSG,blob,size);memcpy(bad,blob,size);
    reject_cpu_restore(NULL,size,-EINVAL,blob,size);
    reject_cpu_restore(blob,size-1,-EBADMSG,blob,size);
    LqTcgArmSnapshotView view;CHECK(lq_tcg_arm_snapshot_envelope(&runner,blob,size,&view)==0);
    size_t arm=view.sections[1].data-blob;
    bad[arm+63]|=1;reject_cpu_restore(bad,size,-EBADMSG,blob,size);memcpy(bad,blob,size);
    /* Native header/model mismatch is refused before touching state. */
    bad[64]^=1;reject_cpu_restore(bad,size,-EXDEV,blob,size);memcpy(bad,blob,size);
    static const uint8_t marker[]={5,5,'c','p','u','/','m',0,0,0,4};
    size_t m=0;
    for(size_t i=0;i+sizeof(marker)<=view.sections[1].size;++i)
        if(!memcmp(blob+arm+i,marker,sizeof(marker))) {CHECK(!m);m=arm+i+sizeof(marker);}
    CHECK(m && m+44<=size);stl_be_p(bad+m+40,7);
    reject_cpu_restore(bad,size,-EBADMSG,blob,size);memcpy(bad,blob,size);
    bql_unlock();CHECK(lq_tcg_arm_restore_cpu(&runner,blob,size)==-EINVAL);bql_lock();
    archive_unchanged(blob,size);++rejected_restores;
    RestoreForeign foreign={blob,size,123};QemuThread thread;
    bql_unlock();qemu_thread_create(&thread,"cpu-restore-foreign",foreign_restore,&foreign,QEMU_THREAD_JOINABLE);
    qemu_thread_join(&thread);bql_lock();
    CHECK(foreign.status==-EINVAL);archive_unchanged(blob,size);++rejected_restores;
    unsigned work_before=restore_work;
    async_run_on_cpu(cpu,restore_queued,RUN_ON_CPU_NULL);
    reject_cpu_restore(blob,size,-EBUSY,blob,size);process_queued_cpu_work(cpu);
    CHECK(restore_work==work_before+1);
    CPUBreakpoint *bp;CPUWatchpoint *wp;
    CHECK(cpu_breakpoint_insert(cpu,0x300,BP_GDB,&bp)==0);
    CHECK(cpu_watchpoint_insert(cpu,0x20000100,4,BP_GDB|BP_MEM_ACCESS,&wp)==0);
    wp->flags|=BP_WATCHPOINT_HIT;cpu->watchpoint_hit=wp;
    for(unsigned i=0;i<16;++i) env->regs[i]^=0x100;
    memset(env->xregs,0x5a,sizeof(env->xregs));env->pc=123;
    env->spsr=123;memset(env->banked_spsr,0x5a,sizeof(env->banked_spsr));
    memset(env->banked_r13,0x5a,sizeof(env->banked_r13));memset(env->banked_r14,0x5a,sizeof(env->banked_r14));
    memset(env->usr_regs,0x5a,sizeof(env->usr_regs));memset(env->fiq_regs,0x5a,sizeof(env->fiq_regs));
    memset(env->elr_el,0x5a,sizeof(env->elr_el));memset(env->sp_el,0x5a,sizeof(env->sp_el));
    xpsr_write(env,XPSR_T|XPSR_Z|XPSR_C,~XPSR_EXCP);
    env->exclusive_addr=0x20000004;env->exclusive_val=123;env->exclusive_high=456;
    env->exception.syndrome=123;env->exception.fsr=456;env->exception.vaddress=789;
    env->v7m.vecbase[M_REG_NS]^=0x80;env->v7m.basepri[M_REG_NS]^=0x10;
    env->v7m.control[M_REG_NS]^=3;env->v7m.ccr[M_REG_NS]^=0x200;
    env->v7m.cfsr[M_REG_NS]^=1;env->v7m.hfsr^=2;env->v7m.dfsr^=4;
    env->v7m.mmfar[M_REG_NS]^=8;env->v7m.bfar^=16;env->v7m.mpu_ctrl[M_REG_NS]^=1;
    env->v7m.exception=exception?0:16;env->v7m.faultmask[M_REG_NS]^=1;env->v7m.primask[M_REG_NS]^=1;
    env->v7m.csselr[0]^=1;env->v7m.csselr[1]^=1;env->v7m.scr[M_REG_NS]^=2;env->v7m.other_sp^=0x100;
    for(unsigned i=0;i<32;++i) for(unsigned j=0;j<2;++j) env->vfp.zregs[i].d[j]^=UINT64_C(0x5a5a123456789abc);
    for(unsigned i=0;i<16;++i) if(i!=ARM_VFP_FPSCR) env->vfp.xregs[i]^=0x1234;
    vfp_set_fpscr(env,FPSR_NZCVQC_MASK);
    for(unsigned i=0;i<2;++i) {
        env->v7m.fpcar[i]^=0x100;env->v7m.fpccr[i]^=0x100;env->v7m.fpdscr[i]^=0x100;env->v7m.cpacr[i]^=0x100;
    }
    env->v7m.nsacr^=0x100;env->pmsav7.rnr[M_REG_NS]=(decoded.mpu_rnr+1)%decoded.mpu_regions;
    for(unsigned i=0;i<decoded.mpu_regions;++i) {
        env->pmsav7.drbar[i]^=0x200;env->pmsav7.drsr[i]^=0x100;env->pmsav7.dracr[i]^=0x100;
    }
    env->halt_reason=NOT_HALTED;env->event_register=!decoded.event_register;
    env->irq_line_state^=CPU_INTERRUPT_HARD;cpu->interrupt_request^=CPU_INTERRUPT_HARD;
    cpu->halted=!decoded.halted;cpu->exception_index=EXCP_ATOMIC;cpu->crash_occurred=!decoded.crash_occurred;
    ARM_CPU(cpu)->power_state=decoded.powered_off?PSCI_ON:PSCI_OFF;
    io.cycles+=101;qatomic_set(&runner.exit_requested,1);
    CHECK(lq_tcg_arm_restore_cpu(&runner,blob,size)==0);
    CHECK(cpu->icount_budget==0 && cpu->icount_extra==0 && !cpu->neg.icount_decr.u16.low);
    CHECK(!cpu->watchpoint_hit && !(wp->flags&BP_WATCHPOINT_HIT));
    CHECK(cpu_breakpoint_test(cpu,0x300,BP_GDB) && (wp->flags&BP_GDB));
    CHECK(!qatomic_read(&runner.exit_requested) && io.cycles==decoded.cycles);
    archive_unchanged(blob,size);
    CHECK(lq_tcg_arm_restore_cpu(&runner,blob,size)==0);archive_unchanged(blob,size);
    CHECK(lq_tcg_clock_capture(cpu,&clock_after)==0 && !memcmp(&clock_before,&clock_after,sizeof(clock_before)));
    CHECK((uint64_t)icount_get_raw()==raw && qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)==now);
    CHECK(!native_load_calls);
    cpu_breakpoint_remove_by_ref(cpu,bp);cpu_watchpoint_remove_by_ref(cpu,wp);
    printf("ARM core restore CPU: state=%u exception=%u pc=%u cycles=%" PRIu64 " roundtrip=1 nativeLoads=0 clocks=unchanged\n",restored_states,exception,decoded.regs[15],decoded.cycles);
    ++restored_states;g_free(bad);g_free(blob);
}
