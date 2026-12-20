/* Snapshot-v2 clock metadata preflight. Fixture only.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static void check_snapshot_clocks(CPUState *cpu,const uint8_t *buf,size_t length,
                                  const LqTcgArmSnapshotView *view)
{
    uint8_t *bad=g_memdup2(buf,length), *wire=bad+160;
    uint8_t roundtrip[LQ_TCG_CLOCK_WIRE_SIZE];
    CHECK(lq_tcg_clock_encode(&view->clock,roundtrip,sizeof(roundtrip))==0);
    CHECK(!memcmp(roundtrip,buf+160,sizeof(roundtrip)));
    for (unsigned i=0;i<LQ_TCG_CLOCK_WIRE_SIZE;++i) {
        if ((i>=4 && i<8) || i>=112) {
            wire[i]=1; reject_envelope(bad,length,-EBADMSG,"clock-reserved"); wire[i]=0;
        }
    }
    stl_be_p(wire,99); reject_envelope(bad,length,-EPROTONOSUPPORT,"clock-mode"); memcpy(bad,buf,length);
    stq_be_p(wire+16,ldq_be_p(wire+16)^1); reject_envelope(bad,length,-EBADMSG,"clock-global-projection"); memcpy(bad,buf,length);
    stq_be_p(wire+8,INT64_MAX); reject_envelope(bad,length,-ERANGE,"clock-bias-overflow"); memcpy(bad,buf,length);
    stq_be_p(wire+8,INT64_MIN); reject_envelope(bad,length,-ERANGE,"clock-negative-absolute"); memcpy(bad,buf,length);
    stq_be_p(bad+24,ldq_be_p(buf+24)-1); reject_envelope(bad,length,-EBADMSG,"clock-header-projection"); memcpy(bad,buf,length);
    if (view->clock.mode==LQ_TCG_CLOCK_RATIONAL) {
        static const unsigned offsets[]={48,64,72,80,96,104};
        static const uint64_t values[]={UINT64_MAX,0,0,UINT64_MAX,0,UINT64_MAX};
        for (unsigned i=0;i<G_N_ELEMENTS(offsets);++i) {
            stq_be_p(wire+offsets[i],values[i]); reject_envelope(bad,length,-ERANGE,"clock-range"); memcpy(bad,buf,length);
        }
        for (unsigned offset=56;offset<=88;offset+=32) {
            stq_be_p(wire+offset,view->clock.own.hz); reject_envelope(bad,length,-ERANGE,"clock-phase"); memcpy(bad,buf,length);
        }
        stq_be_p(wire+72,view->clock.own.period_num+1); reject_envelope(bad,length,-EBADMSG,"clock-effective-rates"); memcpy(bad,buf,length);
        wire[31]=1; reject_envelope(bad,length,-EBADMSG,"clock-unused"); memcpy(bad,buf,length);
    } else {
        static const uint64_t values[]={UINT64_C(0x7ff8000000000000),UINT64_C(0x7ff0000000000000),
            UINT64_C(0xbff0000000000000),UINT64_C(0x43e0000000000000)};
        for (unsigned offset=24;offset<=32;offset+=8) {
            for (unsigned i=0;i<G_N_ELEMENTS(values);++i) {
                stq_be_p(wire+offset,values[i]); reject_envelope(bad,length,-ERANGE,"clock-double"); memcpy(bad,buf,length);
            }
        }
        stq_be_p(wire+40,0); reject_envelope(bad,length,-ERANGE,"clock-period"); memcpy(bad,buf,length);
        wire[55]=1; reject_envelope(bad,length,-EBADMSG,"clock-unused"); memcpy(bad,buf,length);
    }
    LqTcgClockSample other={0};
    other.mode=view->clock.mode==LQ_TCG_CLOCK_LEGACY ? LQ_TCG_CLOCK_RATIONAL : LQ_TCG_CLOCK_LEGACY;
    if (other.mode==LQ_TCG_CLOCK_LEGACY) other.legacy_period_ps=62500;
    else {other.own.hz=other.global.hz=1;other.own.period_num=other.global.period_num=62500;}
    CHECK(lq_tcg_clock_encode(&other,wire,LQ_TCG_CLOCK_WIRE_SIZE)==0);
    stq_be_p(bad+24,0); reject_envelope(bad,length,-EXDEV,"clock-cross-mode"); memcpy(bad,buf,length);
    other=view->clock;
    if (other.mode==LQ_TCG_CLOCK_LEGACY) other.legacy_period_ps+=1;
    else {++other.own.period_num;++other.global.period_num;}
    CHECK(lq_tcg_clock_encode(&other,wire,LQ_TCG_CLOCK_WIRE_SIZE)==0);
    reject_envelope(bad,length,-EXDEV,"clock-current-rate");
    g_free(bad);
}
