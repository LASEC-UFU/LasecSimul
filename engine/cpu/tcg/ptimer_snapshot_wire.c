/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "ptimer_snapshot.h"
int lq_tcg_ptimer_decode(const void *buf, size_t size, LqTcgPtimerSnapshot *out)
{
    if (!buf || !out || size != LQ_TCG_PTIMER_WIRE_SIZE) return -EINVAL;
    const uint8_t *p = buf;
    if (ldl_be_p(p) != LQ_TCG_PTIMER_SNAPSHOT_VERSION) return -EPROTONOSUPPORT;
    if (ldl_be_p(p + 108)) return -EBADMSG;
    LqTcgPtimerSnapshot s = {0};
    s.version = ldl_be_p(p);s.policy = ldl_be_p(p + 4);
    s.enabled = ldl_be_p(p + 8);s.priority = ldl_be_p(p + 12);
    s.limit = ldq_be_p(p + 16);s.delta = ldq_be_p(p + 24);s.period_frac = ldl_be_p(p + 32);
    int64_t *fields[] = {&s.period,&s.last_event,&s.next_event,&s.native_now_ns,
                        &s.core_now_ps,&s.probe_ps,&s.probe_next_ps,&s.event_ps};
    for (unsigned i = 0; i < G_N_ELEMENTS(fields); ++i) {
        uint64_t value = ldq_be_p(p + 36 + 8 * i);
        if (value > INT64_MAX) return -EBADMSG;
        *fields[i] = value;
    }
    s.event_sequence = ldq_be_p(p + 100);
    if (s.policy > UINT8_MAX || s.enabled > 2 || s.core_now_ps == LQ_TIME_NEVER ||
        s.probe_ps < s.core_now_ps || s.probe_next_ps <= s.probe_ps || s.probe_next_ps == LQ_TIME_NEVER ||
        s.next_event < s.last_event || s.native_now_ns > INT64_MAX - 3 ||
        (s.enabled ? (s.event_ps < s.core_now_ps || s.event_ps == LQ_TIME_NEVER) : s.event_ps != LQ_TIME_NEVER)) return -EBADMSG;
    *out = s;return 0;
}
int lq_tcg_ptimer_encode(const LqTcgPtimerSnapshot *s, void *buf, size_t size)
{
    if (!s || !buf || size != LQ_TCG_PTIMER_WIRE_SIZE) return -EINVAL;
    uint8_t wire[LQ_TCG_PTIMER_WIRE_SIZE] = {0};
    stl_be_p(wire,s->version);stl_be_p(wire+4,s->policy);stl_be_p(wire+8,s->enabled);stl_be_p(wire+12,s->priority);
    stq_be_p(wire+16,s->limit);stq_be_p(wire+24,s->delta);stl_be_p(wire+32,s->period_frac);
    int64_t fields[] = {s->period,s->last_event,s->next_event,s->native_now_ns,
                       s->core_now_ps,s->probe_ps,s->probe_next_ps,s->event_ps};
    for (unsigned i = 0; i < G_N_ELEMENTS(fields); ++i) {
        if (fields[i] < 0) return -EBADMSG;
        stq_be_p(wire+36+8*i,fields[i]);
    }
    stq_be_p(wire+100,s->event_sequence);
    LqTcgPtimerSnapshot checked;
    int status = lq_tcg_ptimer_decode(wire,sizeof(wire),&checked);
    if (!status) memcpy(buf,wire,sizeof(wire));
    return status;
}
