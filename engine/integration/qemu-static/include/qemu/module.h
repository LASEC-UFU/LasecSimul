/* LQEMU static-profile compatibility declarations.
 * Independent implementation of the initialization interface used by QEMU's
 * callers. No QEMU module loader/implementation is included.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_STATIC_QEMU_MODULE_H
#define LQEMU_STATIC_QEMU_MODULE_H
#include <stddef.h>
#if defined(BUILD_DSO) || defined(CONFIG_MODULES)
#error The LQEMU static registry does not support QEMU dynamic modules
#endif

typedef struct Error Error;
typedef enum {
    MODULE_INIT_MIGRATION = 0, MODULE_INIT_BLOCK = 1, MODULE_INIT_OPTS = 2,
    MODULE_INIT_QOM = 3, MODULE_INIT_TRACE = 4, MODULE_INIT_XEN_BACKEND = 5,
    MODULE_INIT_LIBQOS = 6, MODULE_INIT_FUZZ_TARGET = 7, MODULE_INIT_MAX = 8
} module_init_type;

void register_module_init(void (*callback)(void), module_init_type phase);
void register_dso_module_init(void (*callback)(void), module_init_type phase);
void module_call_init(module_init_type phase);
int module_load(const char *prefix, const char *name, Error **error);
int module_load_qom(const char *type, Error **error);
void module_load_qom_all(void);
void module_allow_arch(const char *architecture);

typedef struct QemuModinfo {
    const char *name, *arch;
    const char **objs, **deps, **opts;
} QemuModinfo;
extern const QemuModinfo qemu_modinfo[];
void module_init_info(const QemuModinfo *information);
/* Development evidence: number of callbacks registered in this library copy. */
size_t lqemu_static_registry_count(void);

/* The constructor only records a callback; startup phases invoke callbacks in
 * their registration order. Unique counters avoid exporting constructor names. */
#define LQ_MODULE_JOIN_RAW(a, b) a##b
#define LQ_MODULE_JOIN(a, b) LQ_MODULE_JOIN_RAW(a, b)
#define LQ_MODULE_RECORD(callback, phase, unique) \
    static void __attribute__((constructor)) LQ_MODULE_JOIN(lq_record_, unique)(void) { \
        register_module_init((callback), (phase)); \
    }
#define module_init(callback, phase) LQ_MODULE_RECORD(callback, phase, __COUNTER__)
#define block_init(callback) module_init(callback, MODULE_INIT_BLOCK)
#define opts_init(callback) module_init(callback, MODULE_INIT_OPTS)
#define type_init(callback) module_init(callback, MODULE_INIT_QOM)
#define trace_init(callback) module_init(callback, MODULE_INIT_TRACE)
#define xen_backend_init(callback) module_init(callback, MODULE_INIT_XEN_BACKEND)
#define libqos_init(callback) module_init(callback, MODULE_INIT_LIBQOS)
#define fuzz_target_init(callback) module_init(callback, MODULE_INIT_FUZZ_TARGET)
#define migration_init(callback) module_init(callback, MODULE_INIT_MIGRATION)
#define block_module_load(name, error) module_load("block-", name, error)
#define ui_module_load(name, error) module_load("ui-", name, error)
#define audio_module_load(name, error) module_load("audio-", name, error)

/* Annotation protocol consumed by QEMU's metadata preprocessing scripts. */
#ifdef QEMU_MODINFO
#define LQ_MODULE_INFO(kind, value) MODINFO_START kind value MODINFO_END
#else
#define LQ_MODULE_INFO(kind, value)
#endif
#define modinfo(kind, value) LQ_MODULE_INFO(kind, value)
#define module_obj(value) LQ_MODULE_INFO(obj, value)
#define module_dep(value) LQ_MODULE_INFO(dep, value)
#define module_arch(value) LQ_MODULE_INFO(arch, value)
#define module_opts(value) LQ_MODULE_INFO(opts, value)
#define module_kconfig(value) LQ_MODULE_INFO(kconfig, value)
#endif
