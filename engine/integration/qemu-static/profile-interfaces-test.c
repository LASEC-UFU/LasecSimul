/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "sysemu/sysemu.h"
#include "sysemu/runstate.h"
#include "qapi/error.h"
#include "qom/object.h"
#include "migration/register.h"
#include "migration/savevm.h"
#include "net/eth.h"

static unsigned checks;
static uint64_t digest = UINT64_C(1469598103934665603);
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "interface check: %s:%d %s\n", __FILE__, __LINE__, #x); abort(); } ++checks; } while (0)
static void mix(uint64_t v) { digest = (digest ^ v) * UINT64_C(1099511628211); }
typedef struct State {
    unsigned tag, last, calls, prepare_calls;
    bool active;
    int prepare_result;
    uint64_t weight;
    Error **errp;
} State;
static QEMUFile *const token_file = (QEMUFile *)(uintptr_t)0x1234;
static MigrationState *const token_state = (MigrationState *)(uintptr_t)0x5678;
static State *note(void *opaque, unsigned id)
{
    State *s = opaque;
    CHECK(s->tag == 1 || s->tag == 2);
    s->last = id; ++s->calls; mix(id + 32 * s->tag);
    return s;
}
static int load(QEMUFile *f, void *p, int version)
{ note(p, 1); CHECK(f == token_file && version == 37); return -1; }
static int load_open(QEMUFile *f, void *p, Error **e)
{ State *s = note(p, 2); CHECK(f == token_file && e == s->errp); return -2; }
static int load_close(void *p) { note(p, 3); return -3; }
static int prepare(void *p, Error **e)
{
    State *s = note(p, 4); CHECK(e == s->errp); ++s->prepare_calls;
    if (s->prepare_result < 0) error_setg(e, "fixture prepare rejected");
    return s->prepare_result;
}
static int save_open(QEMUFile *f, void *p, Error **e)
{ State *s = note(p, 5); CHECK(f == token_file && e == s->errp); return -5; }
static void save(QEMUFile *f, void *p) { note(p, 6); CHECK(f == token_file); }
static int iterate(QEMUFile *f, void *p) { note(p, 7); CHECK(f == token_file); return -7; }
static int precopy(QEMUFile *f, void *p) { note(p, 8); CHECK(f == token_file); return -8; }
static int postcopy(QEMUFile *f, void *p) { note(p, 9); CHECK(f == token_file); return -9; }
static void save_close(void *p) { note(p, 10); }
static void exact(void *p, uint64_t *a, uint64_t *b)
{ State *s = note(p, 11); *a += s->weight; *b += 3 * s->weight; }
static void estimate(void *p, uint64_t *a, uint64_t *b)
{ State *s = note(p, 12); *a += 2 * s->weight; *b += 4 * s->weight; }
static bool active(void *p) { return note(p, 13)->active; }
static bool active_iterate(void *p) { return note(p, 14)->active; }
static bool has_postcopy(void *p) { return note(p, 15)->active; }
static int resume(MigrationState *m, void *p) { note(p, 16); CHECK(m == token_state); return -16; }
static bool ack(void *p) { return note(p, 17)->active; }
static const SaveVMHandlers hooks = {
    .save_state = save, .save_prepare = prepare, .save_setup = save_open, .save_cleanup = save_close,
    .save_live_complete_postcopy = postcopy, .save_live_complete_precopy = precopy,
    .is_active = active, .has_postcopy = has_postcopy, .is_active_iterate = active_iterate,
    .save_live_iterate = iterate, .state_pending_estimate = estimate, .state_pending_exact = exact,
    .load_state = load, .load_setup = load_open, .load_cleanup = load_close,
    .resume_prepare = resume, .switchover_ack_needed = ack
};
#define SIG(field, fn) CHECK(__builtin_types_compatible_p(__typeof__(hooks.field), __typeof__(&fn)))
static void callbacks(void)
{
    Error *error = NULL;
    State s = { .tag = 1, .weight = (UINT64_C(1) << 40) + 11, .errp = &error };
    SIG(save_state, save); SIG(save_prepare, prepare); SIG(save_setup, save_open); SIG(save_cleanup, save_close);
    SIG(save_live_complete_postcopy, postcopy); SIG(save_live_complete_precopy, precopy);
    SIG(is_active, active); SIG(has_postcopy, has_postcopy); SIG(is_active_iterate, active_iterate);
    SIG(save_live_iterate, iterate); SIG(state_pending_estimate, estimate); SIG(state_pending_exact, exact);
    SIG(load_state, load); SIG(load_setup, load_open); SIG(load_cleanup, load_close);
    SIG(resume_prepare, resume); SIG(switchover_ack_needed, ack);
    for (int pass = 0; pass < 2; ++pass) {
        uint64_t a = 5, b = 11;
        s.active = pass != 0;
        CHECK(hooks.load_state(token_file, &s, 37) == -1 && s.last == 1);
        CHECK(hooks.load_setup(token_file, &s, &error) == -2 && s.last == 2);
        CHECK(hooks.load_cleanup(&s) == -3 && s.last == 3);
        s.prepare_result = -17;
        CHECK(hooks.save_prepare(&s, &error) == -17 && s.last == 4);
        CHECK(error && strstr(error_get_pretty(error), "fixture prepare rejected"));
        error_free(error); error = NULL;
        CHECK(hooks.save_setup(token_file, &s, &error) == -5 && s.last == 5);
        hooks.save_state(token_file, &s); CHECK(s.last == 6);
        CHECK(hooks.save_live_iterate(token_file, &s) == -7 && s.last == 7);
        CHECK(hooks.save_live_complete_precopy(token_file, &s) == -8 && s.last == 8);
        CHECK(hooks.save_live_complete_postcopy(token_file, &s) == -9 && s.last == 9);
        hooks.save_cleanup(&s); CHECK(s.last == 10);
        hooks.state_pending_exact(&s, &a, &b); CHECK(a == 5 + s.weight && b == 11 + 3 * s.weight && s.last == 11);
        a = 5; b = 11;
        hooks.state_pending_estimate(&s, &a, &b); CHECK(a == 5 + 2 * s.weight && b == 11 + 4 * s.weight && s.last == 12);
        CHECK(hooks.is_active(&s) == s.active && s.last == 13);
        CHECK(hooks.is_active_iterate(&s) == s.active && s.last == 14);
        CHECK(hooks.has_postcopy(&s) == s.active && s.last == 15);
        CHECK(hooks.resume_prepare(token_state, &s) == -16 && s.last == 16);
        CHECK(hooks.switchover_ack_needed(&s) == s.active && s.last == 17);
    }
    CHECK(s.calls == 34);
}
static void registry(void)
{
    Error *error = NULL;
    State a = { .tag = 1, .active = true, .weight = (UINT64_C(1) << 40) + 11, .errp = &error };
    State b = { .tag = 2, .active = false, .weight = (UINT64_C(1) << 41) + 13, .errp = &error };
    uint64_t x, y;
    qemu_savevm_state_pending_exact(&x, &y); CHECK(x == 0 && y == 0);
    CHECK(register_savevm_live("lqemu-interface", 0, 1, &hooks, &a) == 0);
    CHECK(register_savevm_live("lqemu-interface", 1, 1, &hooks, &b) == 0);
    qemu_savevm_state_pending_estimate(&x, &y); CHECK(x == 2 * a.weight && y == 4 * a.weight);
    qemu_savevm_state_pending_exact(&x, &y); CHECK(x == a.weight && y == 3 * a.weight);
    b.active = true;
    qemu_savevm_state_pending_estimate(&x, &y); CHECK(x == 2 * (a.weight + b.weight) && y == 4 * (a.weight + b.weight));
    qemu_savevm_state_pending_exact(&x, &y); CHECK(x == a.weight + b.weight && y == 3 * (a.weight + b.weight));
    CHECK(qemu_savevm_state_prepare(&error) == 0 && error == NULL);
    CHECK(a.prepare_calls == 1 && b.prepare_calls == 1);
    a.prepare_result = -17;
    CHECK(qemu_savevm_state_prepare(&error) == -17 && error != NULL);
    error_free(error); error = NULL;
    unregister_savevm(NULL, "lqemu-interface", &a);
    unregister_savevm(NULL, "lqemu-interface", &a);
    qemu_savevm_state_pending_exact(&x, &y); CHECK(x == b.weight && y == 3 * b.weight);
    unregister_savevm(NULL, "lqemu-interface", &b);
    qemu_savevm_state_pending_estimate(&x, &y); CHECK(x == 0 && y == 0);
    qemu_savevm_state_pending_exact(&x, &y); CHECK(x == 0 && y == 0);
}
static void padding(void)
{
    uint8_t source[192], backup[192], out[256];
    const size_t capacities[] = { 60, 61, 64, 192 };
    for (unsigned i = 0; i < sizeof(source); ++i) source[i] = i * 73 + 17;
    memcpy(backup, source, sizeof(source));
    for (size_t n = 0; n <= 128; ++n) for (unsigned cap = 0; cap < 4; ++cap)
    for (unsigned src = 0; src < 4; ++src) for (unsigned dst = 0; dst < 4; ++dst) {
        size_t length = capacities[cap];
        memset(out, 0xa5, sizeof(out));
        CHECK(eth_pad_short_frame(out + dst, &length, source + src, n) == (n < 60));
        CHECK(length == (n < 60 ? 60 : capacities[cap]));
        CHECK(memcmp(source, backup, sizeof(source)) == 0);
        for (unsigned i = 0; i < sizeof(out); ++i) {
            uint8_t expected = 0xa5;
            if (n < 60 && i >= dst && i < dst + 60) expected = i - dst < n ? source[src + i - dst] : 0;
            CHECK(out[i] == expected); mix(out[i]);
        }
        mix(length);
    }
}
static int count_eeprom(Object *obj, void *opaque)
{
    unsigned *count = opaque;
    if (object_dynamic_cast(obj, "at24c-eeprom")) ++*count;
    return object_child_foreach(obj, count_eeprom, opaque);
}
#define OFFSET(field) printf("\"" #field "\":%zu,", offsetof(SaveVMHandlers, field))
int qemu_default_main(void) { int status = qemu_main_loop(); qemu_cleanup(status); return status; }
int (*qemu_main)(void) = qemu_default_main;
int main(int argc, char **argv)
{
    qemu_init(argc, argv);
    unsigned eeproms = 0;
    bool present = object_class_by_name("at24c-eeprom") != NULL;
    const char *expect = getenv("LQEMU_INTERFACE_EEPROM");
    CHECK(expect && (strcmp(expect, "0") == 0 || strcmp(expect, "1") == 0));
    CHECK(present == (strcmp(expect, "1") == 0));
    if (present) object_child_foreach(object_get_root(), count_eeprom, &eeproms);
    CHECK(eeproms == 0);
    callbacks(); registry(); padding();
    printf("profile interfaces: checks=%u digest=%016" PRIx64 " padding=8256 callbacks=17 eeprom=%s\n", checks, digest, present ? "registered-unused" : "absent");
    printf("profile interface layout: {");
    OFFSET(save_state); OFFSET(save_prepare); OFFSET(save_setup); OFFSET(save_cleanup);
    OFFSET(save_live_complete_postcopy); OFFSET(save_live_complete_precopy); OFFSET(is_active); OFFSET(has_postcopy);
    OFFSET(is_active_iterate); OFFSET(save_live_iterate); OFFSET(state_pending_estimate); OFFSET(state_pending_exact);
    OFFSET(load_state); OFFSET(load_setup); OFFSET(load_cleanup); OFFSET(resume_prepare); OFFSET(switchover_ack_needed);
    printf("\"size\":%zu}\n", sizeof(SaveVMHandlers)); fflush(stdout);
    qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
    return qemu_default_main();
}
