/* Real snapshot CPU decoder checks; fixture only.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static unsigned cpu_snapshot_cases;
int __real_lq_tcg_arm_snapshot_cpu(LqTcgArmRunner *,const void *,size_t,LqTcgArmCpuSnapshot *);
int __wrap_lq_tcg_arm_snapshot_cpu(LqTcgArmRunner *,const void *,size_t,LqTcgArmCpuSnapshot *);
static size_t cpu_find_node(const uint8_t *data,size_t size,const char *name)
{
    size_t n=strlen(name);
    for (size_t at=0;at+6+n+4<=size;++at) {
        if (data[at]==5 && data[at+1]==n && !memcmp(data+at+2,name,n)) return at;
    }
    return SIZE_MAX;
}
static size_t cpu_node(const uint8_t *data,size_t size,const char *name)
{
    size_t at=cpu_find_node(data,size,name); CHECK(at!=SIZE_MAX); return at;
}
int __wrap_lq_tcg_arm_snapshot_cpu(LqTcgArmRunner *r,const void *buf,size_t size,LqTcgArmCpuSnapshot *out)
{
    int status=__real_lq_tcg_arm_snapshot_cpu(r,buf,size,out);
    if (control>=11 && control<=13 && status==-EBADMSG) {
        LqTcgArmSnapshotView v;
        if (!__real_lq_tcg_arm_snapshot_envelope(r,buf,size,&v) && v.sections[1].size>644) {
            const uint8_t *arm=v.sections[1].data;
            if (control==11 && (ldl_be_p(arm+60)&1)) return 0;
            if (control==13 && arm[639]=='X') return 0;
            if (control==12) {
                size_t at=cpu_find_node(arm,v.sections[1].size,"cpu/pmsav7-rnr");
                if (at!=SIZE_MAX && ldl_be_p(arm+at+6+strlen("cpu/pmsav7-rnr"))>=ARM_CPU(r->io->cpu)->pmsav7_dregion) return 0;
            }
        }
    }
    if (control==14 && !status) out->arm_bytes[0]^=1;
    return status;
}
static void cpu_reject(const void *buf,size_t length,int expected,const char *label)
{
    LqTcgArmCpuSnapshot out,before;
    memset(&out,0xa5,sizeof(out)); memcpy(&before,&out,sizeof(out));
    int status=lq_tcg_arm_snapshot_cpu(&runner,buf,length,&out);
    if (status!=expected) { printf("TCG CPU refusal: case=%s status=%d expected=%d\n",label,status,expected); fflush(stdout); }
    CHECK(status==expected); CHECK(!memcmp(&out,&before,sizeof(out))); ++cpu_snapshot_cases;
}
static void cpu_row(unsigned index,const LqTcgArmCpuSnapshot *s)
{
    printf("TCG CPU row: index=%u r0=%u sp=%u pc=%u xpsr=%u exception=%u pending=%d irq=%u halted=%u off=%u control=%u primask=%u faultmask=%u basepri=%u other_sp=%u d0=%" PRIu64 " fpscr=%u rnr=%u base0=%u event=%u crash=%u\n",
           index,s->regs[0],s->regs[13],s->regs[15],s->xpsr,s->m[10],s->exception_index,s->interrupt_request,s->halted,s->powered_off,s->m[2],s->primask,s->faultmask,s->m[1],s->other_sp,s->vfp_words[0],s->fpscr,s->mpu_rnr,s->mpu_base[0],s->event_register,s->crash_occurred); fflush(stdout);
}
static void check_cpu_snapshot(CPUState *cpu,const uint8_t *buf,size_t length,unsigned index)
{
    unsigned saves=native_saves,loads=native_loads;
    LqTcgArmCpuSnapshot state;
    LqTcgArmSnapshotView view;
    CPUARMState *env=&ARM_CPU(cpu)->env;
    CHECK(lq_tcg_arm_snapshot_envelope(&runner,buf,length,&view)==0);
    CHECK(lq_tcg_arm_snapshot_cpu(&runner,buf,length,&state)==0);
    for (unsigned i=0;i<16;++i) CHECK(state.regs[i]==env->regs[i]);
    CHECK(state.halted==cpu->halted && state.interrupt_request==cpu->interrupt_request && state.exception_index==cpu->exception_index);
    CHECK(state.m[10]==env->v7m.exception && state.m[1]==env->v7m.basepri[M_REG_NS] && state.other_sp==env->v7m.other_sp);
    CHECK(state.fpscr==vfp_get_fpscr(env) && state.vfp_words[0]==*aa32_vfp_dreg(env,0));
    CHECK(state.mpu_rnr==env->pmsav7.rnr[M_REG_NS] && state.mpu_base[0]==env->pmsav7.drbar[0]);
    if (memcmp(state.arm_bytes,view.sections[1].data,state.arm_size)) { puts("TCG CPU snapshot copy mismatch"); fflush(stdout); }
    CHECK(!memcmp(state.common_bytes,view.sections[0].data,state.common_size) && !memcmp(state.arm_bytes,view.sections[1].data,state.arm_size));
    cpu_row(index,&state);
    CHECK(lq_tcg_arm_snapshot_cpu(&runner,buf,length,NULL)==-EINVAL);
    uint8_t *changed=g_malloc(length+9000); memcpy(changed,buf,length);
    CHECK(lq_tcg_arm_snapshot_cpu(&runner,changed,length,(LqTcgArmCpuSnapshot *)changed)==-EINVAL);
    CHECK(!memcmp(changed,buf,length));
    size_t arm=view.sections[1].data-buf, common=view.sections[0].data-buf;
    changed[arm+63]|=1; cpu_reject(changed,length,-EBADMSG,"cpu-pc"); memcpy(changed,buf,length);
    changed[arm+55]|=1; cpu_reject(changed,length,-EBADMSG,"cpu-sp"); memcpy(changed,buf,length);
    stl_be_p(changed+arm+328,state.xpsr|1); cpu_reject(changed,length,-EBADMSG,"cpu-xpsr"); memcpy(changed,buf,length);
    stl_be_p(changed+common,2); cpu_reject(changed,length,-EBADMSG,"cpu-halted"); memcpy(changed,buf,length);
    stl_be_p(changed+common+4,0x80000000); cpu_reject(changed,length,-EBADMSG,"cpu-irq"); memcpy(changed,buf,length);
    stl_be_p(changed+arm+568,1); cpu_reject(changed,length,-EBADMSG,"cpu-cpreg-count"); memcpy(changed,buf,length);
    static const char *names[]={"cpu/vfp","cpu/m","cpu/m/faultmask-primask","cpu/m/csselr","cpu/m/scr","cpu/m/other-sp","cpu/m/fp","cpu/pmsav7-rnr","cpu/pmsav7","cpu/irq-line-state"};
    for (unsigned n=0;n<G_N_ELEMENTS(names);++n) {
        size_t at=arm+cpu_node(buf+arm,view.sections[1].size,names[n]);
        size_t header=6+strlen(names[n]);
        for (unsigned byte=0;byte<header-4;++byte) {
            changed[at+byte]^=1; cpu_reject(changed,length,-EBADMSG,"cpu-subsection"); changed[at+byte]^=1;
        }
        changed[at+header-1]^=0x40; cpu_reject(changed,length,-EPROTONOSUPPORT,"cpu-version"); changed[at+header-1]^=0x40;
    }
    changed[arm+639]='X'; cpu_reject(changed,length,-EBADMSG,"cpu-unknown"); memcpy(changed,buf,length);
    size_t rnr=arm+cpu_node(buf+arm,view.sections[1].size,"cpu/pmsav7-rnr")+6+strlen("cpu/pmsav7-rnr");
    stl_be_p(changed+rnr,state.mpu_regions); cpu_reject(changed,length,-EBADMSG,"cpu-rnr"); memcpy(changed,buf,length);
    size_t m=arm+cpu_node(buf+arm,view.sections[1].size,"cpu/m")+6+strlen("cpu/m");
    static const unsigned moff[]={0,4,8,36,40};
    static const uint32_t mval[]={1,256,8,8,UINT32_MAX};
    for (unsigned i=0;i<G_N_ELEMENTS(moff);++i) {
        stl_be_p(changed+m+moff[i],mval[i]); cpu_reject(changed,length,-EBADMSG,"cpu-m-field"); memcpy(changed,buf,length);
    }
    size_t p=arm+cpu_node(buf+arm,view.sections[1].size,"cpu/pmsav7")+6+strlen("cpu/pmsav7");
    for (unsigned group=0;group<3;++group) {
        stl_be_p(changed+p+group*state.mpu_regions*4,group==0 ? 1 : UINT32_MAX);
        cpu_reject(changed,length,-EBADMSG,"cpu-mpu"); memcpy(changed,buf,length);
    }
    /* Reframe every strict prefix so envelope success cannot hide body errors. */
    for (unsigned section=0;section<2;++section) {
        size_t start=view.sections[section].data-buf, original=view.sections[section].size;
        for (size_t prefix=0;prefix+1<original;++prefix) {
            size_t cut=original-prefix-1,total=length-cut;
            memcpy(changed,buf,start+prefix); changed[start+prefix]=0;
            memcpy(changed+start+prefix+1,buf+start+original,length-start-original);
            stl_be_p(changed+12,total); stl_be_p(changed+start-8,prefix+1);
            LqTcgArmCpuSnapshot out,before; memset(&out,0xa5,sizeof(out)); memcpy(&before,&out,sizeof(out));
            int status=lq_tcg_arm_snapshot_cpu(&runner,changed,total,&out);
            CHECK(status!=0); CHECK(!memcmp(&out,&before,sizeof(out))); ++cpu_snapshot_cases;
        }
    }
    memcpy(changed,buf,length);
    /* These sections alone do not validate a malformed controller payload. */
    size_t nvic=view.sections[2].data-buf;
    changed[nvic+6]=changed[nvic+7]=0;
    CHECK(lq_tcg_arm_snapshot_cpu(&runner,changed,length,&state)==0);
    CHECK(native_saves==saves && native_loads==loads);
    if (index==1) {
        int old=cpu->exception_index; cpu->exception_index=EXCP_DEBUG;
        size_t n=0; CHECK(lq_tcg_arm_save(&runner,NULL,0,&n)==0);
        uint8_t *variant=g_malloc(n); CHECK(lq_tcg_arm_save(&runner,variant,n,&n)==0);
        cpu->exception_index=old;
        unsigned before_save=native_saves,before_load=native_loads;
        CHECK(lq_tcg_arm_snapshot_cpu(&runner,variant,n,&state)==0 && state.exception_index==EXCP_DEBUG);
        cpu_row(4,&state); CHECK(native_saves==before_save && native_loads==before_load);
        char *path=g_strdup_printf("%s/cpu-async.bin",getenv("LQEMU_TCG_SNAPSHOT_DIR"));
        CHECK(g_file_set_contents(path,(const char *)variant,n,NULL)); g_free(path);
        LqTcgArmSnapshotView async_view; CHECK(lq_tcg_arm_snapshot_envelope(&runner,variant,n,&async_view)==0);
        size_t off=async_view.sections[0].data-variant+cpu_node(async_view.sections[0].data,async_view.sections[0].size,"cpu_common/exception_index")+6+strlen("cpu_common/exception_index");
        stl_be_p(variant+off,0xdeadbeef); cpu_reject(variant,n,-EBADMSG,"cpu-exception"); g_free(variant);
    }
    size_t n=0; CHECK(lq_tcg_arm_save(&runner,changed,length,&n)==0 && n==length && !memcmp(changed,buf,length));
    g_free(changed);
}
