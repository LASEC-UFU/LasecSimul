/* Included by the real CPU snapshot fixture; never part of the runtime.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static unsigned controller_cases;
static uint8_t *past_rich;
static size_t past_rich_length;
int __real_lq_tcg_arm_snapshot_controllers(LqTcgArmRunner *,const void *,size_t,LqTcgControllerSnapshot *);
int __wrap_lq_tcg_arm_snapshot_controllers(LqTcgArmRunner *,const void *,size_t,LqTcgControllerSnapshot *);
int __wrap_lq_tcg_arm_snapshot_controllers(LqTcgArmRunner *r,const void *buf,size_t size,LqTcgControllerSnapshot *out)
{
    int status=__real_lq_tcg_arm_snapshot_controllers(r,buf,size,out);
    if (control==7 && status==-EBADMSG) {
        LqTcgArmSnapshotView view;
        if (!__real_lq_tcg_arm_snapshot_envelope(r,buf,size,&view) && view.sections[2].size>=12 && !lduw_be_p(view.sections[2].data+6)) return 0;
    }
    if (control==8 && status==-EXDEV) return 0;
    if (control==9 && status==-ERANGE && buf && size>=160 && !ldq_be_p((const uint8_t *)buf+24)) return 0;
    if (control==10 && !status && out->shift_ns) {
        out->timer_last-=out->shift_ns; out->timer_next-=out->shift_ns;
        if (out->timer_expiry!=-1) out->timer_expiry-=out->shift_ns;
        out->dwt_since-=out->shift_ns;
    }
    return status;
}
static void controller_reject(const uint8_t *buf,size_t length,int expected,const char *label)
{
    LqTcgControllerSnapshot out,before;
    memset(&out,0xa5,sizeof(out)); memcpy(&before,&out,sizeof(out));
    int status=lq_tcg_arm_snapshot_controllers(&runner,buf,length,&out);
    if (status!=expected) { printf("TCG controller refusal: case=%s status=%d expected=%d\n",label,status,expected); fflush(stdout); }
    CHECK(status==expected); CHECK(!memcmp(&out,&before,sizeof(out))); ++controller_cases;
}
static void controller_row(unsigned index,const LqTcgControllerSnapshot *s)
{
    printf("TCG controller row: index=%u shift=%" PRId64 " enabled=%u last=%" PRId64 " next=%" PRId64 " expiry=%" PRId64 " since=%" PRId64 " count=%u limit=%" PRIu64 " period=%" PRId64 " frac=%u group=%u cpu_mul=%u cpu_div=%u dwt_mul=%u dwt_div=%u\n",
           index,s->shift_ns,s->timer_enabled,s->timer_last,s->timer_next,s->timer_expiry,s->dwt_since,s->dwt_count,s->timer_limit,s->timer_period,s->timer_period_frac,s->priority_group,s->cpu_clock.multiplier,s->cpu_clock.divider,s->dwt_clock.multiplier,s->dwt_clock.divider); fflush(stdout);
}
static void check_controllers(CPUState *cpu,const uint8_t *buf,size_t length,unsigned index)
{
    unsigned saves=native_saves,loads=native_loads;
    LqTcgControllerSnapshot state;
    LqTcgArmSnapshotView view;
    CHECK(lq_tcg_arm_snapshot_envelope(&runner,buf,length,&view)==0);
    CHECK(lq_tcg_arm_snapshot_controllers(&runner,buf,length,&state)==0);
    CHECK(state.saved_ns==view.saved_ns && !state.shift_ns && state.num_irq==system_of(cpu)->nvic.num_irq);
    for (unsigned i=0;i<512;++i) {
        VecInfo *v=&system_of(cpu)->nvic.vectors[i]; LqTcgSnapshotVector *s=&state.vectors[i];
        CHECK(s->priority==v->prio && s->enabled==v->enabled && s->pending==v->pending && s->active==v->active && s->level==v->level);
    }
    controller_row(index,&state);
    CHECK(lq_tcg_arm_snapshot_controllers(&runner,buf,length,NULL)==-EINVAL);
    uint8_t *changed=g_malloc(length+1); memcpy(changed,buf,length);
    CHECK(lq_tcg_arm_snapshot_controllers(&runner,changed,length,(LqTcgControllerSnapshot *)changed)==-EINVAL);
    CHECK(!memcmp(changed,buf,length));
    size_t nvic=view.sections[2].data-buf, systick=view.sections[3].data-buf, dwt=view.sections[4].data-buf;
    CHECK(view.sections[3].size==82 && view.sections[4].size==29);
    changed[nvic+6]=changed[nvic+7]=0; controller_reject(changed,length,-EBADMSG,"nvic-reset"); memcpy(changed,buf,length);
    for (unsigned i=0;i<512;++i) {
        if (i<1 || i>3) {
            stw_be_p(changed+nvic+i*6,256); controller_reject(changed,length,-EBADMSG,"nvic-priority"); memcpy(changed+nvic+i*6,buf+nvic+i*6,2);
        }
        for (unsigned field=2;field<6;++field) {
            changed[nvic+i*6+field]=2; controller_reject(changed,length,-EBADMSG,"nvic-bool"); changed[nvic+i*6+field]=buf[nvic+i*6+field];
        }
        if (i<16) {
            changed[nvic+i*6+5]=1; controller_reject(changed,length,-EBADMSG,"nvic-internal-level"); changed[nvic+i*6+5]=0;
        }
    }
    stl_be_p(changed+nvic+3072,8); controller_reject(changed,length,-EBADMSG,"nvic-group"); memcpy(changed,buf,length);
    for (unsigned which=0;which<3;++which) {
        size_t offset=which==0 ? systick : which==1 ? systick+8 : dwt;
        changed[offset]^=1; controller_reject(changed,length,-EXDEV,"controller-clock"); changed[offset]^=1;
    }
    static const unsigned sysoff[]={16,20,28,29,37,45,49};
    static const uint64_t sysval[]={0x80000000,1,2,0x1000000,0x1000000,0,1};
    for (unsigned i=0;i<G_N_ELEMENTS(sysoff);++i) {
        unsigned n=i==0 || i==5 ? 4 : i==2 ? 1 : 8;
        if (n==1) changed[systick+sysoff[i]]=sysval[i];
        else if (n==4) stl_be_p(changed+systick+sysoff[i],i==5 ? state.timer_period_frac^1 : sysval[i]);
        else stq_be_p(changed+systick+sysoff[i],sysval[i]);
        controller_reject(changed,length,-EBADMSG,"systick-field"); memcpy(changed,buf,length);
    }
    changed[systick+28]^=1; controller_reject(changed,length,-EBADMSG,"systick-enabled"); memcpy(changed,buf,length);
    for (unsigned offset=57;offset<=65;offset+=8) {
        stq_be_p(changed+24,0); stq_be_p(changed+systick+offset,INT64_MAX);
        controller_reject(changed,length,-ERANGE,"controller-overflow"); memcpy(changed,buf,length);
    }
    stq_be_p(changed+24,0); stq_be_p(changed+dwt+20,INT64_MAX);
    controller_reject(changed,length,-ERANGE,"controller-overflow"); memcpy(changed,buf,length);
    if (state.timer_enabled) {
        stq_be_p(changed+24,0); stq_be_p(changed+systick+57,0); stq_be_p(changed+systick+65,0); stq_be_p(changed+systick+73,INT64_MAX);
        controller_reject(changed,length,-ERANGE,"controller-overflow"); memcpy(changed,buf,length);
        stq_be_p(changed+systick+73,UINT64_MAX); controller_reject(changed,length,-EBADMSG,"timer-pending"); memcpy(changed,buf,length);
    }
    for (unsigned offset=8;offset<=12;offset+=4) {
        stl_be_p(changed+dwt+offset,offset==8 ? 0 : UINT32_MAX);
        controller_reject(changed,length,-EBADMSG,"dwt-bits"); memcpy(changed,buf,length);
    }
    stl_be_p(changed+dwt+12,state.demcr^(1u<<16)); controller_reject(changed,length,-EBADMSG,"debug-monitor"); memcpy(changed,buf,length);
    /* Keep the outer frame valid while truncating every controller body. */
    for (unsigned section=2;section<5;++section) {
        size_t start=view.sections[section].data-buf, original=view.sections[section].size;
        for (size_t prefix=0;prefix+1<original;++prefix) {
            size_t cut=original-prefix-1, total=length-cut;
            memcpy(changed,buf,start+prefix); changed[start+prefix]=0;
            memcpy(changed+start+prefix+1,buf+start+original,length-start-original);
            stl_be_p(changed+12,total); stl_be_p(changed+start-8,prefix+1);
            controller_reject(changed,total,-EBADMSG,"controller-prefix");
        }
    }
    memcpy(changed,buf,length);
    /* This reader does not validate the CPU payloads, even with valid devices. */
    size_t arm=view.sections[1].data-buf; changed[arm+63]|=1;
    CHECK(lq_tcg_arm_snapshot_controllers(&runner,changed,length,&state)==0);
    if (index==1) { past_rich=g_memdup2(buf,length); past_rich_length=length; }
    if (index==2) {
        LqTcgControllerSnapshot old,translated;
        CHECK(lq_tcg_arm_snapshot_controllers(&runner,past_rich,past_rich_length,&translated)==0);
        CHECK(__real_lq_tcg_arm_snapshot_controllers(&runner,buf,length,&old)==0);
        LqTcgArmSnapshotView old_view; CHECK(lq_tcg_arm_snapshot_envelope(&runner,past_rich,past_rich_length,&old_view)==0);
        CHECK(translated.shift_ns>0 && translated.timer_enabled==1 && translated.dwt_count==123);
        controller_row(4,&translated);
        int64_t expected_last=(int64_t)ldq_be_p(old_view.sections[3].data+57)+translated.shift_ns;
        if (translated.timer_last!=expected_last) { puts("TCG controller later phase mismatch"); fflush(stdout); }
        CHECK(translated.timer_last==expected_last);
        CHECK(translated.timer_next==(int64_t)ldq_be_p(old_view.sections[3].data+65)+translated.shift_ns);
        CHECK(translated.timer_expiry==translated.timer_next && translated.dwt_since==translated.saved_ns+translated.shift_ns);
    }
    CHECK(native_saves==saves && native_loads==loads);
    if (index==1) {
        ARMv7MState *system=system_of(cpu);
        CHECK(clock_set_mul_div(system->systick[M_REG_NS].cpuclk,2,3));
        CHECK(clock_set_mul_div(system->dwt.cpuclk,3,5));
        size_t n=0; CHECK(lq_tcg_arm_save(&runner,NULL,0,&n)==0);
        uint8_t *variant=g_malloc(n); CHECK(lq_tcg_arm_save(&runner,variant,n,&n)==0);
        unsigned before_save=native_saves,before_load=native_loads;
        CHECK(lq_tcg_arm_snapshot_controllers(&runner,variant,n,&state)==0);
        CHECK(state.cpu_clock.multiplier==2 && state.cpu_clock.divider==3 && state.dwt_clock.multiplier==3 && state.dwt_clock.divider==5);
        controller_row(5,&state); CHECK(native_saves==before_save && native_loads==before_load);
        LqTcgArmSnapshotView variant_view;
        CHECK(lq_tcg_arm_snapshot_envelope(&runner,variant,n,&variant_view)==0);
        uint8_t *bad=g_memdup2(variant,n);
        for (unsigned which=0;which<2;++which) {
            size_t start=(which ? variant_view.sections[4].data : variant_view.sections[3].data+8)-variant;
            for (unsigned byte=0;byte<14;++byte) {
                bad[start+8+byte]^=1; controller_reject(bad,n,-EBADMSG,"muldiv-name"); bad[start+8+byte]^=1;
            }
            bad[start+25]^=1; controller_reject(bad,n,-EPROTONOSUPPORT,"muldiv-version"); bad[start+25]^=1;
            for (unsigned offset=26;offset<=30;offset+=4) {
                bad[start+offset]^=1; controller_reject(bad,n,-EXDEV,"muldiv-value"); bad[start+offset]^=1;
            }
        }
        g_free(bad);
        char *path=g_strdup_printf("%s/controller-muldiv.bin",getenv("LQEMU_TCG_SNAPSHOT_DIR"));
        CHECK(g_file_set_contents(path,(const char *)variant,n,NULL)); g_free(path);
        CHECK(clock_set_mul_div(system->systick[M_REG_NS].cpuclk,1,1)); CHECK(clock_set_mul_div(system->dwt.cpuclk,1,1));
        controller_reject(variant,n,-EBADMSG,"clock-shape"); g_free(variant);
    }
    size_t n=0; CHECK(lq_tcg_arm_save(&runner,changed,length,&n)==0 && n==length && !memcmp(changed,buf,length));
    g_free(changed);
}
