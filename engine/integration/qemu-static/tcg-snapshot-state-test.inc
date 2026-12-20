/* Joined decoding, native IRQ eligibility and controlled exception entries.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static unsigned state_control, state_cases;
typedef struct StateForeign {const uint8_t *buf;size_t size;} StateForeign;
int __real_lq_tcg_arm_snapshot_state(LqTcgArmRunner *,const void *,size_t,LqTcgArmSnapshotState *);
int __wrap_lq_tcg_arm_snapshot_state(LqTcgArmRunner *,const void *,size_t,LqTcgArmSnapshotState *);
int __wrap_lq_tcg_arm_snapshot_state(LqTcgArmRunner *r,const void *buf,size_t size,LqTcgArmSnapshotState *out)
{
    int status=__real_lq_tcg_arm_snapshot_state(r,buf,size,out);
    if((state_control==1 || state_control==4) && status==-EBADMSG) {
        LqTcgArmCpuSnapshot c;LqTcgControllerSnapshot d;LqTcgSnapshotIrq irq;
        if(!__real_lq_tcg_arm_snapshot_cpu(r,buf,size,&c) &&
           !__real_lq_tcg_arm_snapshot_controllers(r,buf,size,&d) &&
           !lq_tcg_arm_snapshot_irq(r,&c,&d,&irq) && irq.line_asserted!=!!(c.interrupt_request&CPU_INTERRUPT_HARD)) {
            if(state_control==1) return 0;
            if(out) memset(out,0,sizeof(*out));
        }
    }
    if(state_control==2 && status==-EBADMSG) {
        LqTcgArmSnapshotView v;
        if(!__real_lq_tcg_arm_snapshot_envelope(r,buf,size,&v) && v.sections[2].size>6 && v.sections[2].data[2]==1) return 0;
    }
    if(state_control==3 && !status && out->pending_service==LQ_TCG_SERVICE_SEMIHOST) out->pending_service=0;
    return status;
}
static void state_reject(const void *buf,size_t size,int expected,const char *label)
{
    LqTcgArmSnapshotState *out=g_malloc(sizeof(*out)),*before=g_malloc(sizeof(*before));
    memset(out,0xa5,sizeof(*out));memcpy(before,out,sizeof(*out));
    int status=lq_tcg_arm_snapshot_state(&runner,buf,size,out);
    if(status!=expected){printf("TCG joined refusal: case=%s status=%d expected=%d\n",label,status,expected);fflush(stdout);}
    if(memcmp(out,before,sizeof(*out))){printf("TCG joined refusal: case=%s output_modified=1\n",label);fflush(stdout);}
    CHECK(status==expected);CHECK(!memcmp(out,before,sizeof(*out)));++state_cases;
    g_free(before);g_free(out);
}
static void *foreign_state(void *opaque)
{
    StateForeign *r=opaque;
    state_reject(r->buf,r->size,-EINVAL,"foreign");return NULL;
}
static void state_row(unsigned index,const LqTcgArmSnapshotState *s)
{
    printf("TCG joined row: index=%u pending=%u pending_prio=%d active_prio=%d exec_prio=%d active=%u line=%u take=%u ipsr_active=%u service=%u requests=%u saved=%" PRIu64 " shift=%" PRId64 "\n",
        index,s->irq.pending_vector,s->irq.pending_priority,s->irq.active_priority,s->irq.execution_priority,
        s->irq.active_count,s->irq.line_asserted,s->irq.can_take,s->irq.ipsr_active,s->pending_service,s->control_requests,s->cpu.saved_ns,s->controllers.shift_ns);
    uint8_t wire[LQ_TCG_CLOCK_WIRE_SIZE];
    printf("TCG joined clock row: index=%u saved=",index);CHECK(lq_tcg_clock_encode(&s->saved_clock,wire,sizeof(wire))==0);
    for(unsigned i=0;i<sizeof(wire);++i) printf("%02x",wire[i]);
    printf(" target=");CHECK(lq_tcg_clock_encode(&s->target_clock,wire,sizeof(wire))==0);
    for(unsigned i=0;i<sizeof(wire);++i) printf("%02x",wire[i]);
    puts("");fflush(stdout);
}
static void state_variant(CPUState *cpu,unsigned index,unsigned expected_service)
{
    size_t n=0;CHECK(lq_tcg_arm_save(&runner,NULL,0,&n)==0);
    uint8_t *buf=g_malloc(n);CHECK(lq_tcg_arm_save(&runner,buf,n,&n)==0);
    unsigned saves=native_saves,loads=native_loads;
    LqTcgArmSnapshotState *s=g_malloc(sizeof(*s));
    CHECK(lq_tcg_arm_snapshot_state(&runner,buf,n,s)==0);
    if(s->pending_service!=expected_service){puts("TCG joined service classification mismatch");fflush(stdout);}
    CHECK(s->pending_service==expected_service);
    CHECK(s->irq.pending_vector==system_of(cpu)->nvic.vectpending);
    CHECK(s->irq.active_priority==armv7m_nvic_raw_execution_priority(&system_of(cpu)->nvic));
    CHECK(s->irq.can_take==armv7m_nvic_can_take_pending_exception(&system_of(cpu)->nvic));
    CHECK(native_saves==saves && native_loads==loads);state_row(index,s);
    char *path=g_strdup_printf("%s/joined-%u.bin",getenv("LQEMU_TCG_SNAPSHOT_DIR"),index);
    CHECK(g_file_set_contents(path,(const char *)buf,n,NULL));g_free(path);g_free(s);g_free(buf);
}
static void native_irq_variants(CPUState *cpu,const uint8_t *original,size_t length)
{
    uint64_t raw=icount_get_raw();int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    uint8_t vectors[128],stack[256];
    CHECK(address_space_read(&address_space_memory,BASE+0x200,MEMTXATTRS_UNSPECIFIED,vectors,sizeof(vectors))==MEMTX_OK);
    CHECK(address_space_read(&address_space_memory,SP-sizeof(stack),MEMTXATTRS_UNSPECIFIED,stack,sizeof(stack))==MEMTX_OK);
    uint8_t table[128]={0};stl_le_p(table+16*4,(BASE+0x80)|1);stl_le_p(table+17*4,(BASE+0x80)|1);stl_le_p(table+11*4,(BASE+0x80)|1);
    CHECK(address_space_write(&address_space_memory,BASE+0x200,MEMTXATTRS_UNSPECIFIED,table,sizeof(table))==MEMTX_OK);
    CPUARMState *env=&ARM_CPU(cpu)->env;env->regs[13]=SP;put(cpu,0xe000ed08,BASE+0x200);
    put(cpu,0xe000e400,0x4080);put(cpu,0xe000e100,3);
    qemu_set_irq(qdev_get_gpio_in(DEVICE(system_of(cpu)),0),1);
    CHECK(armv7m_nvic_can_take_pending_exception(&system_of(cpu)->nvic));
    cpu->exception_index=EXCP_IRQ;arm_v7m_cpu_do_interrupt(cpu);cpu->exception_index=-1;
    CHECK(env->v7m.exception==16 && system_of(cpu)->nvic.vectors[16].active);state_variant(cpu,10,LQ_TCG_SERVICE_NONE);
    qemu_set_irq(qdev_get_gpio_in(DEVICE(system_of(cpu)),1),1);
    CHECK(armv7m_nvic_can_take_pending_exception(&system_of(cpu)->nvic));
    cpu->exception_index=EXCP_IRQ;arm_v7m_cpu_do_interrupt(cpu);cpu->exception_index=-1;
    CHECK(env->v7m.exception==17 && system_of(cpu)->nvic.vectors[16].active && system_of(cpu)->nvic.vectors[17].active);
    state_variant(cpu,11,LQ_TCG_SERVICE_NONE);
    qemu_set_irq(qdev_get_gpio_in(DEVICE(system_of(cpu)),0),0);qemu_set_irq(qdev_get_gpio_in(DEVICE(system_of(cpu)),1),0);
    trusted_roundtrip(cpu,original,length);
    /* Guest-writable active bits do not have to agree with IPSR. */
    put(cpu,0xe000ed24,1u<<7);CHECK(!env->v7m.exception && system_of(cpu)->nvic.vectors[11].active);
    state_variant(cpu,12,LQ_TCG_SERVICE_NONE);trusted_roundtrip(cpu,original,length);
    env->regs[13]=SP;put(cpu,0xe000ed08,BASE+0x200);put(cpu,0xe000ed24,1u<<15);
    cpu->exception_index=EXCP_IRQ;arm_v7m_cpu_do_interrupt(cpu);cpu->exception_index=-1;
    CHECK(env->v7m.exception==11 && system_of(cpu)->nvic.vectors[11].active);
    put(cpu,0xe000ed24,0);CHECK(env->v7m.exception==11 && !system_of(cpu)->nvic.vectors[11].active);
    state_variant(cpu,13,LQ_TCG_SERVICE_NONE);trusted_roundtrip(cpu,original,length);
    CHECK(address_space_write(&address_space_memory,BASE+0x200,MEMTXATTRS_UNSPECIFIED,vectors,sizeof(vectors))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,SP-sizeof(stack),MEMTXATTRS_UNSPECIFIED,stack,sizeof(stack))==MEMTX_OK);
    CHECK(raw==(uint64_t)icount_get_raw() && now==qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
}
#include "tcg-snapshot-temporal-test.inc"
static void check_joined(CPUState *cpu,const uint8_t *buf,size_t length,unsigned index)
{
    if(!index){const char *mode=getenv("LQEMU_TCG_STATE_CONTROL");state_control=mode&&!strcmp(mode,"irq-line") ? 1 : mode&&!strcmp(mode,"slot") ? 2 : mode&&!strcmp(mode,"service") ? 3 : mode&&!strcmp(mode,"output") ? 4 : 0;}
    unsigned saves=native_saves,loads=native_loads;uint64_t raw=icount_get_raw();int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    LqTcgArmSnapshotState *s=g_malloc(sizeof(*s));LqTcgArmSnapshotView view;
    CHECK(lq_tcg_arm_snapshot_state(&runner,buf,length,s)==0);CHECK(lq_tcg_arm_snapshot_envelope(&runner,buf,length,&view)==0);
    CHECK(s->cpu.regs[15]==ARM_CPU(cpu)->env.regs[15] && s->irq.pending_vector==system_of(cpu)->nvic.vectpending);
    CHECK(s->irq.active_priority==armv7m_nvic_raw_execution_priority(&system_of(cpu)->nvic));
    CHECK(s->irq.can_take==armv7m_nvic_can_take_pending_exception(&system_of(cpu)->nvic));
    CHECK(!s->pending_service && !s->control_requests);state_row(index,s);
    check_temporal(cpu,buf,length,index);
    state_reject(NULL,length,-EINVAL,"null");CHECK(lq_tcg_arm_snapshot_state(&runner,buf,length,NULL)==-EINVAL);
    uint8_t *bad=g_malloc(length+sizeof(*s));memcpy(bad,buf,length);
    size_t arm=view.sections[1].data-buf,common=view.sections[0].data-buf,nvic=view.sections[2].data-buf;
    size_t irq=arm+cpu_node(buf+arm,view.sections[1].size,"cpu/irq-line-state")+6+strlen("cpu/irq-line-state");
    stl_be_p(bad+common+4,s->cpu.interrupt_request^CPU_INTERRUPT_HARD);stl_be_p(bad+irq,s->cpu.irq_line_state^CPU_INTERRUPT_HARD);
    LqTcgArmCpuSnapshot independent;LqTcgControllerSnapshot devices;
    CHECK(lq_tcg_arm_snapshot_cpu(&runner,bad,length,&independent)==0 && lq_tcg_arm_snapshot_controllers(&runner,bad,length,&devices)==0);
    state_reject(bad,length,-EBADMSG,"irq-line");memcpy(bad,buf,length);
    for(unsigned v=0;v<512;++v) {
        if(v<2 || v==7 || (v>=8 && v<=10) || v==13 || v>=s->controllers.num_irq) {
            bad[nvic+v*6+2]=1;state_reject(bad,length,-EBADMSG,"unused-vector");memcpy(bad+nvic+v*6,buf+nvic+v*6,6);
        }
    }
    bad[nvic+16*6+1]|=1;state_reject(bad,length,-EBADMSG,"priority-bits");memcpy(bad,buf,length);
    static const unsigned fixed[]={2,3,11,14,15};
    for(unsigned i=0;i<G_N_ELEMENTS(fixed);++i){bad[nvic+fixed[i]*6+2]=0;state_reject(bad,length,-EBADMSG,"fixed-enable");memcpy(bad,buf,length);}
    bad[arm+63]|=1;state_reject(bad,length,-EBADMSG,"cpu-body");memcpy(bad,buf,length);
    bad[nvic+6]=bad[nvic+7]=0;state_reject(bad,length,-EBADMSG,"controller-body");memcpy(bad,buf,length);
    CHECK(lq_tcg_arm_snapshot_state(&runner,bad,length,(LqTcgArmSnapshotState *)bad)==-EINVAL);CHECK(!memcmp(bad,buf,length));
    bridge.active=true;state_reject(buf,length,-EINVAL,"active");bridge.active=false;
    bql_unlock();state_reject(buf,length,-EINVAL,"unlocked");bql_lock();
    StateForeign request={buf,length};QemuThread t;
    qemu_thread_create(&t,"state-foreign",foreign_state,&request,QEMU_THREAD_JOINABLE);CHECK(qemu_thread_join(&t)==NULL);
    if(index==2){CHECK(lq_tcg_arm_snapshot_state(&runner,past_snapshot,past_length,s)==0);state_row(4,s);CHECK(s->controllers.shift_ns>0);}
    CHECK(native_saves==saves && native_loads==loads);
    CHECK(raw==(uint64_t)icount_get_raw() && now==qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    /* Returned CPU bytes/controllers remain owned after the input is changed. */
    CHECK(lq_tcg_arm_snapshot_state(&runner,bad,length,s)==0);bad[arm]^=1;
    CHECK(s->cpu.arm_bytes[0]==buf[arm]);g_free(bad);g_free(s);
    if(!index) {
        native_irq_variants(cpu,buf,length);
        static const int services[]={EXCP_DEBUG,EXCP_SEMIHOST,EXCP_ATOMIC,EXCP_IRQ};
        static const unsigned kinds[]={LQ_TCG_SERVICE_ASYNC,LQ_TCG_SERVICE_SEMIHOST,LQ_TCG_SERVICE_ATOMIC,LQ_TCG_SERVICE_ARCHITECTURAL};
        int old=cpu->exception_index,requests=cpu->interrupt_request;
        for(unsigned i=0;i<G_N_ELEMENTS(services);++i){cpu->exception_index=services[i];if(i==3)cpu->interrupt_request|=CPU_INTERRUPT_HALT|CPU_INTERRUPT_DEBUG|CPU_INTERRUPT_RESET;state_variant(cpu,20+i,kinds[i]);cpu->interrupt_request=requests;}
        cpu->exception_index=old;
    }
    if(index==1) {
        CPUARMState *env=&ARM_CPU(cpu)->env;
        put(cpu,0xe000e400,0x50a0);put(cpu,0xe000e100,3);
        qemu_set_irq(qdev_get_gpio_in(DEVICE(system_of(cpu)),1),1);
        put(cpu,0xe000ed1c,0xc0000000);put(cpu,0xe000ed24,1u<<7);
        for(unsigned group=0;group<8;++group) {
            env->v7m.primask[M_REG_NS]=group&1;env->v7m.faultmask[M_REG_NS]=group==2;
            env->v7m.basepri[M_REG_NS]=0x90;put(cpu,0xe000ed0c,0x05fa0000|(group<<8));
            state_variant(cpu,30+group,LQ_TCG_SERVICE_NONE);
        }
        qemu_set_irq(qdev_get_gpio_in(DEVICE(system_of(cpu)),1),0);
        trusted_roundtrip(cpu,buf,length);
        CHECK(raw==(uint64_t)icount_get_raw() && now==qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    }
    if(index==3){printf("TCG joined checks: cases=%u native_irq_states=4 services=4 groups=8 load=0\n",state_cases);fflush(stdout);}
}
