/* Static-only adapter for QEMU's initialization call sites.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "qemu/config-file.h"
#include "lqemu/init_registry.h"

/* Per-library storage: every separately loaded MCU gets its own registry.
 * The actual reference build has fewer than 4096 initialization callbacks. An
 * exceeded limit is a startup error rather than lost registrations. */
static LqInitEntry lq_entries[4096];
static LqInitRegistry lq_registry = {lq_entries, 0, 4096, 0, 0};
#ifdef _WIN32
__declspec(dllexport)
#endif
size_t lqemu_static_registry_count(void) { return lq_registry.count; }
static void lq_module_require(LqInitStatus status) {
    if (status != LQ_INIT_OK) {
        fprintf(stderr, "[LQEMU] static initialization registry failed (%u)\n", (unsigned)status);
        abort();
    }
}
void register_module_init(void (*callback)(void), module_init_type phase) {
    lq_module_require(lq_init_add(&lq_registry, callback, (unsigned)phase));
}
void module_call_init(module_init_type phase) { lq_module_require(lq_init_run(&lq_registry, (unsigned)phase)); }
void register_dso_module_init(void (*callback)(void), module_init_type phase) {
    (void)callback; (void)phase;
    fprintf(stderr, "[LQEMU] dynamic QEMU modules are excluded from this library\n");
    abort();
}
/* QEMU's static build contract: all configured modules are already built in;
 * these calls do not load files, resolve DSOs or allocate host resources. */
int module_load(const char *prefix, const char *name, Error **error) {
    (void)prefix; (void)name; (void)error;
    return 2;
}
int module_load_qom(const char *type, Error **error) { (void)type; (void)error; return 2; }
void module_load_qom_all(void) {}
void module_allow_arch(const char *architecture) { (void)architecture; }
void qemu_load_module_for_opts(const char *group) { (void)group; }
void module_init_info(const QemuModinfo *information) { (void)information; }
