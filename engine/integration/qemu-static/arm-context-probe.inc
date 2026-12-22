/* R01 bounded two-context experiment, composed only in a private DLL.
 * This is not the product service or a reusable lifetime implementation.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/bswap.h"
bool lq_context_probe_admit(const LqTcgArmCoreConfig *);
__declspec(dllexport) int lq_tcg_context_probe(const void *,size_t,unsigned);
typedef struct LqContextProbe {
    const void *image;
    size_t size;
    LqTcgArmInstance *instance[2];
    CPUState *cpu[2];
    QemuThread io;
    QemuSemaphore ready,finish;
    void *host_fiber,*owner_fiber;
    unsigned made,booted,control,owner;
    bool active,building;
    uint8_t rom[2][4096],ram[2][4096];
    unsigned mmio[2];
    int foreign_select,foreign_read;
    uint64_t foreign_value;
    unsigned foreign_bits;
} LqContextProbe;
static LqContextProbe context_probe;

/* Admission is limited to this explicit bootstrap and homogeneous clock.
 * No singleton flag is cleared, and the ordinary provider retains its gate. */
static bool lq_context_probe_active(void){return context_probe.active;}
bool lq_context_probe_admit(const LqTcgArmCoreConfig *cfg)
{
    LqContextProbe *s=&context_probe;
    if(!s->active || !s->building || current_cpu || s->made!=1 ||
       s->control==3 || cfg->clock_hz!=16000000)return false;
    return first_cpu==s->cpu[0] && !CPU_NEXT(first_cpu);
}
static uint32_t context_read(void *opaque,uint32_t address,unsigned size,
                            uint64_t cycle,LqMmioResult *result)
{
    unsigned i=(unsigned)(uintptr_t)opaque;
    context_probe.mmio[i]++;
    return 0x9000+i;
}
static void context_write(void *opaque,uint32_t address,uint32_t value,
                          unsigned size,uint64_t cycle,LqMmioResult *result)
{
    unsigned i=(unsigned)(uintptr_t)opaque;
    if(address!=0x40000000 || size!=4 || value!=8+10*i || cycle!=3) {
        fprintf(stderr,"CONTEXT_MISMATCH MMIO cpu=%u address=%x value=%u cycle=%llu\n",i,address,value,(unsigned long long)cycle);
        fflush(stderr);ExitProcess(36);
    }
    context_probe.mmio[i]++;
}
static void context_board(MachineState *machine)
{
    LqContextProbe *s=&context_probe;s->building=true;
    for(unsigned i=0;i<2;++i) {
        char name[24];snprintf(name,sizeof(name),"context-%u",i);
        LqCpuHost host={.opaque=(void *)(uintptr_t)i,.mmio_read=context_read,.mmio_write=context_write};
        Error *error=NULL;
        s->instance[i]=lq_tcg_arm_instance_new(OBJECT(machine),name,s->image,s->size,&host,&error);
        int status=s->instance[i]?lq_tcg_arm_instance_realize(s->instance[i],&error):-ENOMEM;
        if(status || error) {
            fprintf(stderr,"CONTEXT_REALIZE index=%u status=%d error=%s\n",i,status,error?error_get_pretty(error):"none");
            fflush(stderr);ExitProcess(31);
        }
        s->cpu[i]=lq_tcg_arm_core_cpu(lq_tcg_arm_instance_core(s->instance[i]));s->made++;
    }
    s->building=false;
}
static void context_machine_class(ObjectClass *klass,void *opaque)
{
    MachineClass *mc=MACHINE_CLASS(klass);mc->desc="Private two-context ownership experiment";
    mc->init=context_board;mc->max_cpus=2;mc->default_cpus=2;mc->default_ram_size=0;
    mc->default_cpu_type=ARM_CPU_TYPE_NAME("cortex-m4");
}
static void context_register_machine(void)
{
    static const TypeInfo info={.name=MACHINE_TYPE_NAME("lqemu-context-probe"),.parent=TYPE_MACHINE,.class_init=context_machine_class};
    type_register_static(&info);
}
type_init(context_register_machine)

static void *context_io(void *opaque)
{
    LqContextProbe *s=opaque;
    char words[][48]={"lq-context","-M","lqemu-context-probe","-S","-nodefaults","-display","none","-monitor","none","-serial","null","-accel","tcg,thread=single","-icount","shift=0,align=off,sleep=off"};
    char *argv[G_N_ELEMENTS(words)+1];
    for(unsigned i=0;i<G_N_ELEMENTS(words);++i)argv[i]=words[i];
    argv[G_N_ELEMENTS(words)]=NULL;lqemu_rcu_attach_main();qemu_init(G_N_ELEMENTS(words),argv);
    runtime_require(lqemu_inproc_negotiate_stop_protocol()!=2,"context stop negotiation");vm_start();
    bql_unlock();qemu_sem_post(&s->ready);qemu_sem_wait(&s->finish);
    /* Process-scoped experiment: do not pretend singleton teardown handles
     * both CPUs. The subprocess terminates with both contexts retained. */
    return NULL;
}
static int lq_context_probe_exec(CPUState *cpu)
{
    LqContextProbe *s=&context_probe;unsigned i=cpu==s->cpu[0]?0:1;
    g_assert(cpu==s->cpu[i] && qemu_get_thread_id()==s->owner);
    icount_process_data(cpu);bql_lock();
    if(!(s->booted&(1u<<i))) {
        runtime_require(lq_tcg_arm_instance_attach(s->instance[i]),"context attach");
        s->booted|=1u<<i;
    }
    cpu->halted=true;bql_unlock();icount_prepare_for_run(cpu,INT64_MAX);return EXCP_HALTED;
}
static void WINAPI context_fiber(void *opaque)
{
    lqemu_inproc_vcpu_main(lqemu_inproc_vcpu_arg());abort();
}
static int context_select(unsigned i)
{
    LqContextProbe *s=&context_probe;
    if(i>=2 || qemu_get_thread_id()!=s->owner || bql_locked())return -EPERM;
    for(unsigned n=0;n<2;++n)if(s->cpu[n]->running)return -EBUSY;
    if(s->control!=1)current_cpu=s->cpu[i];
    return 0;
}
static void context_check(int status,const char *operation)
{
    if(status) {
        fprintf(stderr,"CONTEXT_REFUSAL operation=%s status=%d\n",operation,status);
        fflush(stderr);ExitProcess(32);
    }
}
static void context_register_check(unsigned i,uint64_t expected)
{
    uint64_t value=UINT64_MAX;unsigned bits=0;
    context_check(context_select(i),"select for register");
    context_check(lq_tcg_arm_instance_get_reg(context_probe.instance[i],0,&value,&bits),"get register");
    if(value!=expected || bits!=32) {
        fprintf(stderr,"CONTEXT_MISMATCH register cpu=%u actual=%llu expected=%llu bits=%u\n",i,(unsigned long long)value,(unsigned long long)expected,bits);
        fflush(stderr);ExitProcess(33);
    }
}
static void *context_foreign(void *opaque)
{
    LqContextProbe *s=opaque;s->foreign_value=UINT64_C(0xaabbccddeeff0011);s->foreign_bits=0x1234;
    s->foreign_select=context_select(0);
    s->foreign_read=lq_tcg_arm_instance_get_reg(s->instance[0],0,&s->foreign_value,&s->foreign_bits);
    return NULL;
}
/* A subprocess must call ExitProcess/_exit after return, without unloading
 * this retained module or pretending the global service was destroyed. */
__declspec(dllexport) int lq_tcg_context_probe(const void *image,size_t size,unsigned control)
{
    LqContextProbe *s=&context_probe;
    if(s->active || control>3)return -EINVAL;
    s->active=true;s->control=control;s->image=image;s->size=size;s->owner=qemu_get_thread_id();
    s->host_fiber=IsThreadAFiber()?GetCurrentFiber():ConvertThreadToFiberEx(NULL,FIBER_FLAG_FLOAT_SWITCH);
    if(!s->host_fiber)return -EIO;
    s->owner_fiber=CreateFiberEx(0,0,FIBER_FLAG_FLOAT_SWITCH,context_fiber,s);
    if(!s->owner_fiber)return -ENOMEM;
    qemu_sem_init(&s->ready,0);qemu_sem_init(&s->finish,0);
    lqemu_rcu_detach_current();lqemu_inproc_set_fiber_mode(true);lqemu_inproc_set_host(s->host_fiber,runtime_wake,s);
    qemu_thread_create(&s->io,"context-probe-io",context_io,s,QEMU_THREAD_JOINABLE);qemu_sem_wait(&s->ready);
    while(s->booted!=3)SwitchToFiber(s->owner_fiber);
    g_assert(s->made==2 && s->cpu[0]!=s->cpu[1]);
    for(unsigned i=0;i<2;++i) {
        /* Identical guest addresses, different code/backing. movs r0,#N;
         * adds r0,#1; str r0,[r1]; str r0,[r2]; b . . */
        stl_le_p(s->rom[i],0x20001000);stl_le_p(s->rom[i]+4,9);
        stw_le_p(s->rom[i]+8,0x2000|(7+10*i));stw_le_p(s->rom[i]+10,0x3001);
        stw_le_p(s->rom[i]+12,0x6008);stw_le_p(s->rom[i]+14,0x6010);stw_le_p(s->rom[i]+16,0xe7fe);
        context_check(context_select(i),"select for map");
        context_check(lq_tcg_arm_instance_map(s->instance[i],0,4096,s->rom[i],LQ_ACCESS_READ|LQ_ACCESS_EXEC),"map ROM");
        uint8_t *ram=s->ram[s->control==2?0:i];
        context_check(lq_tcg_arm_instance_map(s->instance[i],0x20000000,4096,ram,LQ_ACCESS_READ|LQ_ACCESS_WRITE),"map RAM");
        context_check(lq_tcg_arm_instance_map(s->instance[i],0x40000000,4096,NULL,LQ_ACCESS_READ|LQ_ACCESS_WRITE),"map MMIO");
        context_check(lq_tcg_arm_instance_reset(s->instance[i],LQ_RESET_POWER),"reset");
        context_check(lq_tcg_arm_instance_set_reg(s->instance[i],1,0x20000000),"set r1");
        context_check(lq_tcg_arm_instance_set_reg(s->instance[i],2,0x40000000),"set r2");
    }
    uint64_t expected[2]={0,0};unsigned services=0;
    for(unsigned round=0;round<4;++round) {
        for(unsigned turn=0;turn<2;++turn) {
            unsigned i=round==1?1-turn:turn;
            context_check(context_select(i),"select for run");LqTcgArmRunResult result;
            for(unsigned attempt=0;;++attempt) {
                context_check(lq_tcg_arm_instance_run(s->instance[i],1,tcg_cpu_exec,&result),"run slice");
                if(result.result.instructions || result.result.cycles)break;
                if(attempt==7 || result.native.exception!=EXCP_INTERRUPT || result.result.stop!=LQ_STOP_EXIT) {
                    fprintf(stderr,"CONTEXT_MISMATCH zero-progress cpu=%u native=%d stop=%u attempts=%u\n",i,result.native.exception,result.result.stop,attempt+1);fflush(stderr);ExitProcess(37);
                }
                ++services;
                fprintf(stdout,"CONTEXT_SERVICE cpu=%u round=%u slots=0 instructions=0 native=%d\n",i,round,result.native.exception);
            }
            if(result.result.instructions!=1 || result.result.cycles!=1) {
                fprintf(stderr,"CONTEXT_MISMATCH budget cpu=%u round=%u instructions=%llu cycles=%llu stop=%u native=%d halted=%d exit=%d\n",i,round,(unsigned long long)result.result.instructions,(unsigned long long)result.result.cycles,result.result.stop,result.native.exception,s->cpu[i]->halted,s->cpu[i]->exit_request);fflush(stderr);ExitProcess(34);
            }
            expected[i]=7+10*i+(round>0);
            context_register_check(i,expected[i]);
            context_register_check(1-i,expected[1-i]);
        }
    }
    for(unsigned i=0;i<2;++i) {
        uint32_t value=ldl_le_p(s->ram[i]);
        if(value!=8+10*i || lq_tcg_arm_instance_cycles(s->instance[i])!=4 || s->mmio[i]!=1) {
            fprintf(stderr,"CONTEXT_MISMATCH RAM cpu=%u actual=%u expected=%u\n",i,value,8+10*i);fflush(stderr);ExitProcess(35);
        }
    }
    QemuThread foreign;
    qemu_thread_create(&foreign,"context-foreign",context_foreign,s,QEMU_THREAD_JOINABLE);qemu_thread_join(&foreign);
    if(s->foreign_select!=-EPERM || s->foreign_read!=-EPERM ||
       s->foreign_value!=UINT64_C(0xaabbccddeeff0011) || s->foreign_bits!=0x1234) {
        fprintf(stderr,"CONTEXT_MISMATCH foreign-thread select=%d read=%d\n",s->foreign_select,s->foreign_read);fflush(stderr);ExitProcess(38);
    }
    fprintf(stdout,"CONTEXT_RESULT cpus=2 instructions=8 r0=8,18 ram=8,18 mmio=1,1 ownCycles=4,4 serviceRetained=1 teardown=unproven\n");
    fprintf(stdout,"CONTEXT_SERVICES count=%u\n",services);
    fprintf(stdout,"CONTEXT_FOREIGN select=-1 read=-1 outputPreserved=1\n");
    /* Measure the existing singleton AS-retirement barrier. This mutates
     * context 0 into CLOSING and retains all backing through process exit. */
    context_check(context_select(0),"select for close");bql_lock();
    int closed=lq_tcg_arm_instance_close_owner(s->instance[0]);bql_unlock();
    if(closed!=-ENOTSUP || lq_tcg_arm_instance_phase(s->instance[0])!=LQ_ARM_INSTANCE_CLOSING) {
        fprintf(stderr,"CONTEXT_MISMATCH close status=%d phase=%u\n",closed,lq_tcg_arm_instance_phase(s->instance[0]));fflush(stderr);ExitProcess(39);
    }
    context_check(context_select(1),"select peer after close");
    context_check(lq_tcg_arm_instance_set_reg(s->instance[1],15,11),"set peer PC");
    LqTcgArmRunResult peer;
    for(unsigned attempt=0;;++attempt) {
        context_check(lq_tcg_arm_instance_run(s->instance[1],1,tcg_cpu_exec,&peer),"run peer after close");
        if(peer.result.instructions || peer.result.cycles)break;
        if(attempt==7 || peer.native.exception!=EXCP_INTERRUPT || peer.result.stop!=LQ_STOP_EXIT) {
            fprintf(stderr,"CONTEXT_MISMATCH peer zero-progress\n");fflush(stderr);ExitProcess(41);
        }
    }
    context_register_check(1,19);
    if(peer.result.instructions!=1 || peer.result.cycles!=1 || lq_tcg_arm_instance_cycles(s->instance[1])!=5) {
        fprintf(stderr,"CONTEXT_MISMATCH peer after close budget\n");fflush(stderr);ExitProcess(42);
    }
    fprintf(stdout,"CONTEXT_CLOSE status=-95 phase=closing peerInstructions=1 peerR0=19 peerCycles=5\n");
    fflush(stdout);return 0;
}
