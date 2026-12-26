/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "arm_snapshot_internal.h"
#include "arm_snapshot_controllers.h"

typedef struct Reader {
    const uint8_t *data;
    size_t left;
    int error;
} Reader;

static const uint8_t *take(Reader *r, size_t size)
{
    if (r->error || size > r->left) {
        r->error = -EBADMSG;
        return NULL;
    }
    const uint8_t *data = r->data;
    r->data += size;
    r->left -= size;
    return data;
}

static uint64_t number(Reader *r, unsigned size)
{
    const uint8_t *p = take(r, size);
    if (!p) {
        return 0;
    }
    switch (size) {
    case 1: return *p;
    case 2: return lduw_be_p(p);
    case 4: return ldl_be_p(p);
    case 8: return ldq_be_p(p);
    default: g_assert_not_reached();
    }
}

static int finish(Reader *r)
{
    if (number(r, 1) || r->left || r->error) {
        return -EBADMSG;
    }
    return 0;
}

static int read_clock(Reader *r, Clock *live, LqTcgSnapshotClock *out)
{
    out->period = number(r, 8);
    out->multiplier = 1;
    out->divider = 1;
    if (r->error) {
        return r->error;
    }
    if (live->multiplier != 1 || live->divider != 1) {
        /* The current producer emits this subsection only for nondefaults.
         * Parsing the canonical expected shape avoids speculative subsection
         * lookahead into the following field or clock's period bytes.
         */
        static const uint8_t name[] = {5, 12, 'c','l','o','c','k','/','m','u','l','d','i','v'};
        const uint8_t *header = take(r, sizeof(name));
        if (!header || memcmp(header, name, sizeof(name))) {
            return -EBADMSG;
        }
        if (number(r, 4) != 1) {
            return r->error ? r->error : -EPROTONOSUPPORT;
        }
        out->multiplier = number(r, 4);
        out->divider = number(r, 4);
    }
    if (r->error) {
        return r->error;
    }
    if (!live->divider || out->period != clock_get(live) ||
        out->multiplier != live->multiplier || out->divider != live->divider) {
        return -EXDEV;
    }
    return 0;
}

static int timestamp(Reader *r, int64_t shift, int64_t *out)
{
    uint64_t value = number(r, 8);
    if (r->error) {
        return r->error;
    }
    if (value > (uint64_t)(INT64_MAX - shift)) {
        return -ERANGE;
    }
    *out = value + shift;
    return 0;
}

static int read_nvic(Reader *r, LqTcgControllerSnapshot *state)
{
    for (unsigned i = 0; i < G_N_ELEMENTS(state->vectors); ++i) {
        LqTcgSnapshotVector *v = &state->vectors[i];
        unsigned raw = number(r, 2);
        v->priority = raw >= 0x8000 ? (int)raw - 0x10000 : raw;
        v->enabled = number(r, 1);
        v->pending = number(r, 1);
        v->active = number(r, 1);
        v->level = number(r, 1);
        int expected = i == ARMV7M_EXCP_RESET ? -3 :
                       i == ARMV7M_EXCP_NMI ? -2 : i == ARMV7M_EXCP_HARD ? -1 : 0;
        if (r->error || (expected ? v->priority != expected :
                        (v->priority < 0 || v->priority > 255)) ||
            v->enabled > 1 || v->pending > 1 || v->active > 1 || v->level > 1 ||
            (i < NVIC_INTERNAL_VECTORS && v->level)) {
            return -EBADMSG;
        }
    }
    state->priority_group = number(r, 4);
    return state->priority_group > 7 ? -EBADMSG : finish(r);
}

static int read_systick(Reader *r, SysTickState *live,
                        LqTcgControllerSnapshot *state)
{
    int status = read_clock(r, live->refclk, &state->ref_clock);
    if (!status) {
        status = read_clock(r, live->cpuclk, &state->cpu_clock);
    }
    if (status) {
        return status;
    }
    state->systick_control = number(r, 4);
    /* Kept in VMState v3 for compatibility, unused by this producer. */
    uint64_t legacy = number(r, 8);
    state->timer_enabled = number(r, 1);
    state->timer_limit = number(r, 8);
    state->timer_delta = number(r, 8);
    state->timer_period_frac = number(r, 4);
    uint64_t period = number(r, 8);
    uint64_t selected = state->systick_control & 4 ? state->cpu_clock.period : state->ref_clock.period;
    if (r->error || (state->systick_control & ~UINT32_C(0x10007)) || legacy ||
        state->timer_enabled > 1 || state->timer_limit > 0xffffff ||
        state->timer_delta > 0xffffff || period != selected >> 32 ||
        state->timer_period_frac != (uint32_t)selected ||
        (!clock_has_source(live->refclk) && !(state->systick_control & 4)) ||
        (state->timer_enabled && (!(state->systick_control & 1) || !selected))) {
        return -EBADMSG;
    }
    state->timer_period = period;
    status = timestamp(r, state->shift_ns, &state->timer_last);
    if (!status) {
        status = timestamp(r, state->shift_ns, &state->timer_next);
    }
    if (status) {
        return status;
    }
    uint64_t expiry = number(r, 8);
    if (r->error || state->timer_next < state->timer_last ||
        (state->timer_enabled ? expiry == UINT64_MAX : expiry != UINT64_MAX)) {
        return -EBADMSG;
    }
    state->timer_expiry = -1;
    if (state->timer_enabled) {
        if (expiry > (uint64_t)(INT64_MAX - state->shift_ns)) {
            return -ERANGE;
        }
        state->timer_expiry = expiry + state->shift_ns;
        if (state->timer_expiry != state->timer_next) {
            return -EBADMSG;
        }
    }
    return finish(r);
}

static int read_dwt(Reader *r, ARMv7MDwtState *live,
                    LqTcgControllerSnapshot *state)
{
    int status = read_clock(r, live->cpuclk, &state->dwt_clock);
    if (status) {
        return status;
    }
    state->dwt_control = number(r, 4);
    state->demcr = number(r, 4);
    state->dwt_count = number(r, 4);
    if (r->error || (state->dwt_control & ~UINT32_C(0x007fffff)) != UINT32_C(0x40000000) ||
        (state->demcr & ~UINT32_C(0x010d07f1)) ||
        state->vectors[ARMV7M_EXCP_DEBUG].enabled != !!(state->demcr & (1u << 16))) {
        return -EBADMSG;
    }
    status = timestamp(r, state->core_timer ? 0 : state->shift_ns, &state->dwt_since);
    return status ? status : finish(r);
}

static int read_core_systick(Reader *r, SysTickState *live, LqTcgControllerSnapshot *s)
{
    if (live->cpuclk->multiplier != 1 || live->cpuclk->divider != 1 ||
        live->refclk->multiplier != 1 || live->refclk->divider != 1) return -ENOTSUP;
    s->cpu_clock = (LqTcgSnapshotClock){clock_get(live->cpuclk),1,1};
    s->ref_clock = (LqTcgSnapshotClock){clock_get(live->refclk),1,1};
    s->systick_control = number(r,4);
    uint64_t legacy = number(r,8);
    const uint8_t *wire = take(r,LQ_TCG_PTIMER_WIRE_SIZE);
    if (!wire) return -EBADMSG;
    int status = lq_tcg_ptimer_decode(wire,LQ_TCG_PTIMER_WIRE_SIZE,&s->bound_timer);
    if (status) return status;
    LqTcgPtimerSnapshot *t = &s->bound_timer;
    unsigned policy = PTIMER_POLICY_WRAP_AFTER_ONE_PERIOD | PTIMER_POLICY_NO_COUNTER_ROUND_DOWN |
                      PTIMER_POLICY_NO_IMMEDIATE_RELOAD | PTIMER_POLICY_TRIGGER_ONLY_ON_DECREMENT;
    uint64_t selected = s->systick_control & 4 ? s->cpu_clock.period : s->ref_clock.period;
    if ((s->systick_control & ~UINT32_C(0x10007)) || legacy || t->policy != policy ||
        t->enabled > 1 || t->limit > 0xffffff || t->delta > 0xffffff ||
        t->period != selected >> 32 || t->period_frac != (uint32_t)selected ||
        (!clock_has_source(live->refclk) && !(s->systick_control & 4)) ||
        (t->enabled && (!(s->systick_control & 1) || !selected))) return -EBADMSG;
    s->timer_enabled = t->enabled;s->timer_limit = t->limit;s->timer_delta = t->delta;
    s->timer_period = t->period;s->timer_period_frac = t->period_frac;
    s->timer_last = t->last_event;s->timer_next = t->next_event;
    s->timer_expiry = t->enabled ? t->next_event : -1;
    return finish(r);
}

int lq_tcg_arm_snapshot_controllers_view(ARMv7MState *system,const LqTcgArmSnapshotView *view,LqTcgControllerSnapshot *out)
{
    int status=0;
    LqTcgControllerSnapshot state = {
        .saved_ns = view->saved_ns, .shift_ns = view->shift_ns,
        .num_irq = system->nvic.num_irq,
        .core_timer = view->core_timer,
    };
    for (unsigned i = 2; i < LQ_TCG_ARM_SNAPSHOT_SECTIONS && !status; ++i) {
        Reader r = {view->sections[i].data, view->sections[i].size, 0};
        status = i == 2 ? read_nvic(&r, &state) :
                 i == 3 ? (view->core_timer ? read_core_systick(&r, &system->systick[M_REG_NS], &state) :
                                            read_systick(&r, &system->systick[M_REG_NS], &state)) :
                          read_dwt(&r, &system->dwt, &state);
    }
    if (!status) {
        *out = state;
    }
    return status;
}

int lq_tcg_arm_snapshot_controllers(LqTcgArmRunner *runner, const void *buf,
                                   size_t size, LqTcgControllerSnapshot *out)
{
    if (!out) {
        return -EINVAL;
    }
    LqTcgArmSnapshotView view;
    int status = lq_tcg_arm_snapshot_envelope(runner, buf, size, &view);
    if (status) {
        return status;
    }
    uintptr_t input = (uintptr_t)buf, output = (uintptr_t)out;
    if ((output >= input && output - input < size) ||
        (input >= output && input - output < sizeof(*out))) {
        return -EINVAL;
    }
    ARMv7MState *system;
    status = lq_tcg_arm_snapshot_context(runner, &system);
    if (status) {
        return status;
    }
    return lq_tcg_arm_snapshot_controllers_view(system,&view,out);
}
