/* Native tests of the internal reusable-session API, composed privately.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_session.h"
#include "hw/arm/armv7m.h"
#include "exec/breakpoint.h"
#include "clock_capture.h"
typedef struct PoolHost {unsigned value,writes;uint64_t epoch;} PoolHost;
typedef struct PoolBinding {uint8_t *rom,*ram;PoolHost *host;unsigned value;} PoolBinding;
static unsigned pool_control;
static uint64_t pool_expected_epoch;
static QemuSemaphore pool_admitted,pool_release;
static int pool_armed;
static LqTcgArmSession *pool_foreign_session;
static unsigned pool_round,pool_trace_cpu;
static LqTcgArmSession *pool_peer_session;
static unsigned pool_peer_instructions,pool_reschedules;
void lq_session_probe_admitted(void);
static void pool_fail(unsigned code,const char *reason)
{
    fprintf(stderr,"SESSION_MISMATCH code=%u reason=%s\n",code,reason);fflush(stderr);ExitProcess(code);
}
void lq_session_probe_admitted(void)
{
    if(qemu_get_thread_id()!=context_probe.owner && qatomic_read(&pool_armed)) {
        qemu_sem_post(&pool_admitted);qemu_sem_wait(&pool_release);
    }
}
static uint32_t pool_read(void *opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    pool_fail(73,"unexpected read");return 0;
}
static void pool_write(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    PoolHost *host=opaque;
    if(host->epoch!=pool_expected_epoch)pool_fail(74,"callback epoch");
    if(host->writes || host->value!=value || size!=4 || address!=0x40000000 || cycle!=3)pool_fail(75,"callback payload");
    ++host->writes;
}
static void pool_alloc(PoolBinding *binding,unsigned value,uint64_t epoch)
{
    *binding=(PoolBinding){.value=value};
    binding->rom=VirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    binding->ram=VirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    binding->host=VirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if(!binding->rom || !binding->ram || !binding->host)pool_fail(76,"allocation");
    binding->host->value=value+1;binding->host->epoch=epoch;
    stl_le_p(binding->rom,0x20001000);stl_le_p(binding->rom+4,9);
    stw_le_p(binding->rom+8,0x2000|value);stw_le_p(binding->rom+10,0x3001);
    stw_le_p(binding->rom+12,0x6008);stw_le_p(binding->rom+14,0x6010);stw_le_p(binding->rom+16,0xe7fe);
}
static void pool_protect(PoolBinding *binding)
{
    DWORD before;
    if(!VirtualProtect(binding->rom,4096,PAGE_NOACCESS,&before) ||
       !VirtualProtect(binding->ram,4096,PAGE_NOACCESS,&before) ||
       !VirtualProtect(binding->host,4096,PAGE_NOACCESS,&before))pool_fail(77,"backing protection");
}
static void pool_free(PoolBinding *binding)
{
    if(!VirtualFree(binding->rom,0,MEM_RELEASE) || !VirtualFree(binding->ram,0,MEM_RELEASE) ||
       !VirtualFree(binding->host,0,MEM_RELEASE))pool_fail(78,"backing release");
    *binding=(PoolBinding){0};
}
static int pool_configure(LqTcgArmInstance *instance,void *opaque)
{
    PoolBinding *binding=opaque;CPUState *cpu=lq_tcg_arm_core_cpu(lq_tcg_arm_instance_core(instance));
    ARMv7MState *system=ARMV7M(OBJECT(ARM_CPU(cpu)->env.nvic)->parent);
    uint32_t reload=UINT32_MAX;
    bql_lock();MemTxResult timer=address_space_read(cpu->as,0xe000e014,MEMTXATTRS_UNSPECIFIED,&reload,4);bql_unlock();
    if(lq_tcg_arm_instance_cycles(instance) || cpu->singlestep_enabled || !QTAILQ_EMPTY(&cpu->breakpoints) ||
       !QTAILQ_EMPTY(&cpu->watchpoints) || ARM_CPU(cpu)->env.nvic->vectors[16].level ||
       system->systick[M_REG_NS].control!=4 || timer!=MEMTX_OK || reload)pool_fail(79,"old session state");
    int status=lq_tcg_arm_instance_map(instance,0,4096,binding->rom,5);if(status)return status;
    status=lq_tcg_arm_instance_map(instance,0x20000000,4096,binding->ram,3);if(status)return status;
    status=lq_tcg_arm_instance_map(instance,0x40000000,4096,NULL,3);if(status)return status;
    status=lq_tcg_arm_instance_reset(instance,LQ_RESET_POWER);if(status)return status;
    status=lq_tcg_arm_instance_set_reg(instance,1,0x20000000);if(status)return status;
    return lq_tcg_arm_instance_set_reg(instance,2,0x40000000);
}
static int pool_run(LqTcgArmInstance *instance,void *opaque)
{
    return lq_tcg_arm_instance_run(instance,1,tcg_cpu_exec,opaque);
}
static int pool_get(LqTcgArmInstance *instance,void *opaque)
{
    unsigned bits=0;return lq_tcg_arm_instance_get_reg(instance,0,opaque,&bits);
}
static int pool_peer_pc(LqTcgArmInstance *instance,void *opaque)
{
    return lq_tcg_arm_instance_set_reg(instance,15,11);
}
static int pool_peer_branch(LqTcgArmInstance *instance,void *opaque)
{
    return lq_tcg_arm_instance_set_reg(instance,15,17);
}
static int pool_hold(LqTcgArmInstance *instance,void *opaque)
{
    return lq_tcg_arm_instance_native_hold(instance,(uintptr_t)opaque!=0);
}
static int pool_seed(LqTcgArmInstance *instance,void *opaque)
{
    int status=lq_tcg_arm_instance_breakpoint(instance,0x500,true);if(status)return status;
    status=lq_tcg_arm_instance_watchpoint(instance,0x20000010,4,3,true);if(status)return status;
    status=lq_tcg_arm_instance_set_irq(instance,0,true);if(status)return status;
    CPUState *cpu=lq_tcg_arm_core_cpu(lq_tcg_arm_instance_core(instance));
    bql_lock();cpu_single_step(cpu,SSTEP_ENABLE);
    uint32_t value=cpu_to_le32(10000);
    MemTxResult first=address_space_write(cpu->as,0xe000e014,MEMTXATTRS_UNSPECIFIED,&value,4);
    value=cpu_to_le32(7);MemTxResult second=address_space_write(cpu->as,0xe000e010,MEMTXATTRS_UNSPECIFIED,&value,4);
    bql_unlock();return first==MEMTX_OK && second==MEMTX_OK?0:-EIO;
}
static int pool_trace(LqTcgArmInstance *instance,void *opaque)
{
    LqTcgArmRunResult *result=opaque;LqTcgClockSample sample={0};
    CPUState *cpu=lq_tcg_arm_core_cpu(lq_tcg_arm_instance_core(instance));
    bql_lock();int status=lq_tcg_clock_capture(cpu,&sample);int64_t deadline=qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL);bql_unlock();
    fprintf(stderr,"SESSION_TRACE round=%u cpu=%u native=%d stop=%u pc=%x granted=%llu slots=%llu capture=%d mode=%u ownNs=%.3f globalNs=%.3f ownPs=%lld globalPs=%lld deadlineNs=%lld\n",pool_round,pool_trace_cpu,result->native.exception,result->result.stop,result->result.pc,(unsigned long long)result->native.granted,(unsigned long long)result->native.slots,status,sample.mode,sample.legacy_own_ns,sample.legacy_global_ns,(long long)sample.own.now_ps,(long long)sample.global.now_ps,(long long)deadline);
    fflush(stderr);return 0;
}
static void pool_steps(LqTcgArmSession *session,unsigned count)
{
    for(unsigned i=0;i<count;++i) {
        LqTcgArmRunResult result;
        for(unsigned attempt=0;;++attempt) {
            context_check(lq_tcg_arm_session_call(session,pool_run,&result),"session slice");
            if(result.result.instructions || result.result.cycles)break;
            if(pool_control==4 && !pool_trace_cpu && !result.native.granted && result.native.exception==EXCP_INTERRUPT) {
                if(++pool_reschedules>64)pool_fail(99,"frontier reschedule bound");
                context_check(lq_tcg_arm_session_call(session,pool_trace,&result),"trace frontier");
                context_check(lq_tcg_arm_session_call(pool_peer_session,pool_peer_branch,NULL),"schedule peer frontier");
                pool_trace_cpu=1;pool_steps(pool_peer_session,8);pool_peer_instructions+=8;pool_trace_cpu=0;
                continue;
            }
            if(attempt==7 || result.native.exception!=EXCP_INTERRUPT || result.result.stop!=LQ_STOP_EXIT) {
                context_check(lq_tcg_arm_session_call(session,pool_trace,&result),"trace zero progress");pool_fail(80,"zero progress");
            }
        }
        if(result.result.instructions!=1 || result.result.cycles!=1)pool_fail(81,"session budget");
    }
}
static void pool_close(LqTcgArmSession *session)
{
    for(unsigned attempt=0;;++attempt) {
        int status=lq_tcg_arm_session_close(session);
        if(!status)break;
        if(status!=-EAGAIN || attempt==3000)pool_fail(82,"session close");
        g_usleep(1000);
    }
    context_check(lq_tcg_arm_session_close(session),"repeat session close");
    if(lq_tcg_arm_session_request_exit(session))pool_fail(83,"closed request");
}
static int pool_reentry(LqTcgArmInstance *instance,void *opaque)
{
    LqTcgArmSession *session=opaque;uint64_t value=UINT64_C(0x12345678);
    if(lq_tcg_arm_session_close(session)!=-EBUSY ||
       lq_tcg_arm_session_call(session,pool_get,&value)!=-EBUSY || value!=UINT64_C(0x12345678))pool_fail(84,"reentry");
    return 0;
}
static void *pool_foreign(void *opaque)
{
    uint64_t value=UINT64_C(0x12345678);
    if(lq_tcg_arm_session_call(pool_foreign_session,pool_get,&value)!=-EPERM ||
       lq_tcg_arm_session_close(pool_foreign_session)!=-EPERM || value!=UINT64_C(0x12345678))pool_fail(85,"foreign owner");
    if(!lq_tcg_arm_session_request_exit(pool_foreign_session))pool_fail(86,"admitted request");
    return NULL;
}
static int context_session_pool(void)
{
    const char *parameter=getenv("LASECSIMUL_SESSION_ROUNDS");
    unsigned rounds=parameter?(unsigned)strtoul(parameter,NULL,10):64;
    if(!rounds || rounds>1000)pool_fail(87,"rounds");
    for(unsigned i=0;i<2;++i) {
        for(unsigned attempt=0;;++attempt) {
            int status=lq_tcg_arm_session_prepare(context_probe.instance[i]);
            if(!status)break;
            if(status!=-EAGAIN || attempt==3000)pool_fail(88,"bootstrap binding drain");
            g_usleep(1000);
        }
        context_protect(i);
    }
    PoolBinding peer;pool_alloc(&peer,17,0);LqCpuHost peer_host={peer.host,pool_read,pool_write};LqTcgArmSession *peer_session=NULL;
    context_check(lq_tcg_arm_session_open(context_probe.instance[1],&peer_host,&peer_session),"open peer session");
    pool_peer_session=peer_session;
    context_check(lq_tcg_arm_session_call(peer_session,pool_configure,&peer),"configure peer session");
    pool_expected_epoch=0;pool_steps(peer_session,4);
    PoolBinding old={0};LqTcgArmSession *old_session=NULL;
    qemu_sem_init(&pool_admitted,0);qemu_sem_init(&pool_release,0);
    for(unsigned round=1;round<=rounds;++round) {
        pool_round=round;pool_trace_cpu=0;
        PoolBinding binding;pool_alloc(&binding,7+(round%97),round);
        if(pool_control==2 && round==1)binding.host->epoch=0;
        LqCpuHost host={binding.host,pool_read,pool_write};LqTcgArmSession *session=NULL;
        context_check(lq_tcg_arm_session_open(context_probe.instance[0],&host,&session),"open recycled CPU session");
        if(old_session) {
            if(lq_tcg_arm_session_request_exit(old_session))pool_fail(89,"old handle targeted new binding");
            uint64_t canary=UINT64_C(0x12345678);
            if(lq_tcg_arm_session_call(old_session,pool_get,&canary)!=-EBUSY || canary!=UINT64_C(0x12345678))pool_fail(90,"old call");
        }
        LqTcgArmSession *canary=(void *)(uintptr_t)0x1234;
        if(lq_tcg_arm_session_open(context_probe.instance[0],&host,&canary)!=-EBUSY || canary!=(void *)(uintptr_t)0x1234)pool_fail(91,"occupied CPU/output");
        context_check(lq_tcg_arm_session_call(session,pool_configure,&binding),"configure fresh binding");
        context_check(lq_tcg_arm_session_call(session,pool_reentry,session),"check session reentry");
        pool_expected_epoch=round;pool_steps(session,4);
        uint64_t value=0;context_check(lq_tcg_arm_session_call(session,pool_get,&value),"session result");
        if(value!=binding.value+1 || ldl_le_p(binding.ram)!=value || binding.host->writes!=1)pool_fail(92,"session payload");
        if(old_session){context_check(lq_tcg_arm_session_release(&old_session),"release old tombstone");pool_free(&old);}
        if(pool_control==5 && round==1) {
            context_check(lq_tcg_arm_session_call(session,pool_hold,(void *)(uintptr_t)1),"hold native clock");
            if(lq_tcg_arm_session_close(session)!=-EBUSY)pool_fail(100,"held close preflight");
            context_check(lq_tcg_arm_session_call(session,pool_get,&value),"session usable after held refusal");
            if(!lq_tcg_arm_session_request_exit(session))pool_fail(101,"held refusal admission");
            context_check(lq_tcg_arm_session_call(session,pool_hold,NULL),"release native clock after refusal");
            fprintf(stdout,"SESSION_PREFLIGHT close=EBUSY sessionUsable=1 admissionOpen=1 holdReleased=1\n");
        }
        context_check(lq_tcg_arm_session_call(session,pool_seed,NULL),"seed old IRQ/debug/timer state");
        if(pool_control==1 && round==1) {
            bql_lock();MemoryRegionSection section=memory_region_find(context_probe.cpu[0]->as->root,0,4096);bql_unlock();
            if(!section.mr)pool_fail(93,"mapping pin");
            g_usleep(1000);
            if(lq_tcg_arm_session_close(session)!=-EAGAIN || lq_tcg_arm_session_request_exit(session))pool_fail(94,"pinned close");
            canary=(void *)(uintptr_t)0x1234;
            if(lq_tcg_arm_session_open(context_probe.instance[0],&host,&canary)!=-EBUSY || canary!=(void *)(uintptr_t)0x1234)pool_fail(95,"early reopen");
            bql_lock();memory_region_unref(section.mr);bql_unlock();
            fprintf(stdout,"SESSION_PIN close=EAGAIN earlyReopen=EBUSY outputPreserved=1\n");
        }
        if(pool_control==3 && round==1) {
            QemuThread thread;pool_foreign_session=session;qatomic_set(&pool_armed,1);
            qemu_thread_create(&thread,"session-admitted",pool_foreign,NULL,QEMU_THREAD_JOINABLE);qemu_sem_wait(&pool_admitted);
            if(lq_tcg_arm_session_close(session)!=-EAGAIN || lq_tcg_arm_session_request_exit(session))pool_fail(96,"admission drain");
            qatomic_set(&pool_armed,0);qemu_sem_post(&pool_release);qemu_thread_join(&thread);
            fprintf(stdout,"SESSION_ADMISSION close=EAGAIN foreignOwner=EPERM lateRequest=refused\n");
        }
        pool_close(session);pool_protect(&binding);old=binding;old_session=session;
        pool_trace_cpu=1;context_check(lq_tcg_arm_session_call(peer_session,pool_peer_pc,NULL),"peer select");pool_steps(peer_session,1);
        ++pool_peer_instructions;
        if(pool_control!=4) {
            context_check(lq_tcg_arm_session_call(peer_session,pool_peer_branch,NULL),"fair native horizon");
            pool_steps(peer_session,3);pool_peer_instructions+=3;
        }
        value=0;context_check(lq_tcg_arm_session_call(peer_session,pool_get,&value),"peer result");
        if(value!=18+round || ldl_le_p(peer.ram)!=18 || peer.host->writes!=1)pool_fail(97,"peer contamination");
    }
    context_check(lq_tcg_arm_session_release(&old_session),"last session release");pool_free(&old);
    pool_close(peer_session);pool_protect(&peer);context_check(lq_tcg_arm_session_release(&peer_session),"peer release");pool_free(&peer);
    qemu_sem_destroy(&pool_admitted);qemu_sem_destroy(&pool_release);
    if(context_probe.mmio[0]!=1 || context_probe.mmio[1]!=1 || lq_tcg_runtime_closing())pool_fail(98,"bootstrap callback/service pollution");
    fprintf(stdout,"SESSION_POOL rounds=%u sessions=%u physicalCpus=2 sameService=1 peerUpdates=%u oldHandlesRefused=1 retiredBackingNoaccess=1 terminalPending=1\n",rounds,rounds+1,rounds);
    fprintf(stdout,"SESSION_SCHEDULER peerInstructions=%u frontierReschedules=%u\n",pool_peer_instructions,pool_reschedules);
    fflush(stdout);return 0;
}
