/* Pure temporal guards and explicitly synthetic archive variants. Fixture only.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static unsigned temporal_control, temporal_cases;
int __real_lq_tcg_arm_snapshot_temporal(const LqTcgClockSample *,const LqTcgClockSample *,const LqTcgControllerSnapshot *,LqTcgSnapshotTemporal *);
int __wrap_lq_tcg_arm_snapshot_temporal(const LqTcgClockSample *,const LqTcgClockSample *,const LqTcgControllerSnapshot *,LqTcgSnapshotTemporal *);
static int64_t temporal_frontier(const LqTcgClockSample *s)
{
    int64_t own=s->mode==LQ_TCG_CLOCK_RATIONAL ? s->own.now_ps/1000 : (int64_t)s->legacy_own_ns;
    return MAX(own+s->bias_ns,s->reported_global_ns);
}
int __wrap_lq_tcg_arm_snapshot_temporal(const LqTcgClockSample *saved,const LqTcgClockSample *target,const LqTcgControllerSnapshot *s,LqTcgSnapshotTemporal *out)
{
    int status=__real_lq_tcg_arm_snapshot_temporal(saved,target,s,out);
    if(status==-EBADMSG && saved && s) {
        bool causal=s->dwt_since-s->shift_ns<=temporal_frontier(saved) && s->timer_last-s->shift_ns<=temporal_frontier(saved);
        if(temporal_control==1 && !causal) return 0;
        if(temporal_control==2 && causal && s->timer_enabled) return 0;
    }
    if(!status && temporal_control==3 && out->active && !out->exact_ns_origin) {
        out->pending.edge_ps=(s->timer_expiry-target->bias_ns)*1000;
        out->pending.exact_ns_origin=out->exact_ns_origin=true;
    }
    if(status && temporal_control==4 && out) memset(out,0,sizeof(*out));
    return status;
}
static void temporal_row(unsigned index,const LqTcgArmSnapshotState *s)
{
    const LqTcgSnapshotTemporal *t=&s->temporal;
    printf("TCG temporal row: index=%u saved_frontier=%" PRId64 " target_frontier=%" PRId64 " interval=%" PRIu64 " active=%u exact_ns=%u edge_ps=%" PRId64 " due=%u\n",
        index,t->saved_frontier_ns,t->target_frontier_ns,t->interval_ns,t->active,t->exact_ns_origin,t->pending.edge_ps,t->pending.due);fflush(stdout);
}
static void temporal_reject(const void *buf,size_t n,const LqTcgArmSnapshotState *base,int expected,const char *label)
{
    LqTcgControllerSnapshot devices;CHECK(lq_tcg_arm_snapshot_controllers(&runner,buf,n,&devices)==0);
    LqTcgSnapshotTemporal out,before;memset(&out,0xa5,sizeof(out));memcpy(&before,&out,sizeof(out));
    int status=lq_tcg_arm_snapshot_temporal(&base->saved_clock,&base->target_clock,&devices,&out);
    if(status!=expected){printf("TCG temporal refusal: case=%s status=%d expected=%d\n",label,status,expected);fflush(stdout);}
    if(memcmp(&out,&before,sizeof(out))){puts("TCG temporal refusal output modified");fflush(stdout);}
    CHECK(status==expected);CHECK(!memcmp(&out,&before,sizeof(out)));++temporal_cases;
    state_reject(buf,n,expected,label);
}
static void temporal_variant(uint8_t *buf,size_t n,unsigned index)
{
    LqTcgArmSnapshotState *s=g_malloc(sizeof(*s));CHECK(lq_tcg_arm_snapshot_state(&runner,buf,n,s)==0);temporal_row(index,s);
    char *path=g_strdup_printf("%s/temporal-%u.bin",getenv("LQEMU_TCG_SNAPSHOT_DIR"),index);
    CHECK(g_file_set_contents(path,(const char *)buf,n,NULL));g_free(path);g_free(s);
}
static void check_temporal(CPUState *cpu,const uint8_t *buf,size_t n,unsigned index)
{
    if(!index){const char *mode=getenv("LQEMU_TCG_TEMPORAL_CONTROL");temporal_control=mode&&!strcmp(mode,"causal") ? 1 : mode&&!strcmp(mode,"interval") ? 2 : mode&&!strcmp(mode,"fraction") ? 3 : mode&&!strcmp(mode,"output") ? 4 : 0;}
    unsigned saves=native_saves,loads=native_loads;
    LqTcgArmSnapshotState *s=g_malloc(sizeof(*s));LqTcgArmSnapshotView v;
    CHECK(lq_tcg_arm_snapshot_state(&runner,buf,n,s)==0);temporal_row(index,s);
    CHECK(lq_tcg_arm_snapshot_envelope(&runner,buf,n,&v)==0);
    size_t systick=v.sections[3].data-buf,dwt=v.sections[4].data-buf;
    uint8_t *bad=g_memdup2(buf,n);int64_t future=s->temporal.saved_frontier_ns+1;
    stq_be_p(bad+dwt+20,future);temporal_reject(bad,n,s,-EBADMSG,"future-dwt");memcpy(bad,buf,n);
    stq_be_p(bad+systick+57,future);stq_be_p(bad+systick+65,future+s->temporal.interval_ns);
    if(s->temporal.active)stq_be_p(bad+systick+73,future+s->temporal.interval_ns);
    temporal_reject(bad,n,s,-EBADMSG,"future-last");memcpy(bad,buf,n);
    if(s->temporal.active){stq_be_p(bad+systick+65,s->controllers.timer_next+2);stq_be_p(bad+systick+73,s->controllers.timer_expiry+2);temporal_reject(bad,n,s,-EBADMSG,"timer-interval");memcpy(bad,buf,n);}
    if(!index) {
        LqTcgClockSample newer=s->saved_clock;
        if(newer.mode==LQ_TCG_CLOCK_RATIONAL){newer.own.now_ps+=250;newer.global.now_ps+=250;}
        else{newer.legacy_own_ns+=.25;newer.legacy_global_ns+=.25;}
        CHECK(lq_tcg_clock_encode(&newer,bad+160,LQ_TCG_CLOCK_WIRE_SIZE)==0);
        state_reject(bad,n,-ERANGE,"fractional-future");memcpy(bad,buf,n);
    }
    if(index==1) {
        /* RVR can change without reloading an active countdown. */
        stq_be_p(bad+systick+29,3);stq_be_p(bad+systick+37,7);
        stq_be_p(bad+systick+65,625);stq_be_p(bad+systick+73,625);temporal_variant(bad,n,51);memcpy(bad,buf,n);
        stq_be_p(bad+systick+29,0);temporal_variant(bad,n,52);memcpy(bad,buf,n);
        /* A disabled timer can retain an interval from an older period. */
        stl_be_p(bad+systick+16,s->controllers.systick_control&~1u);bad[systick+28]=0;
        stq_be_p(bad+systick+65,123456914);stq_be_p(bad+systick+73,UINT64_MAX);temporal_variant(bad,n,53);memcpy(bad,buf,n);
        stq_be_p(bad+systick+57,0);stq_be_p(bad+systick+65,62);stq_be_p(bad+systick+73,62);temporal_variant(bad,n,54);memcpy(bad,buf,n);
    }
    if(index==2) {
        /* Synthetic, reachable MMIO timestamp: own time is ahead of global. */
        stl_be_p(bad+dwt+8,0x40000001);stl_be_p(bad+dwt+12,1u<<24);stq_be_p(bad+dwt+20,249);temporal_variant(bad,n,50);
        CHECK(lq_tcg_arm_snapshot_state(&runner,past_rich,past_rich_length,s)==0);temporal_row(4,s);
        if(s->temporal.exact_ns_origin || s->temporal.pending.edge_ps!=249500){puts("TCG temporal fractional rebase mismatch");fflush(stdout);}
        CHECK(!s->temporal.exact_ns_origin && s->temporal.pending.edge_ps==249500);
    }
    CHECK(native_saves==saves && native_loads==loads);g_free(bad);g_free(s);
    if(index==3){printf("TCG temporal checks: cases=%u synthetic=5 old_active=1 enqueue=0\n",temporal_cases);fflush(stdout);}
}
