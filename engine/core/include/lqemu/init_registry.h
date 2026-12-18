/* Static-library initialization registry. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_INIT_REGISTRY_H
#define LQEMU_INIT_REGISTRY_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define LQ_INIT_PHASES 8u
typedef void (*LqInitFunction)(void);
typedef struct LqInitEntry { LqInitFunction function; unsigned phase; } LqInitEntry;
typedef struct LqInitRegistry {
    LqInitEntry *entries;
    size_t count, capacity;
    uint32_t active, finished;
} LqInitRegistry;
typedef enum LqInitStatus { LQ_INIT_OK, LQ_INIT_ARGUMENT, LQ_INIT_FULL, LQ_INIT_REENTRANT } LqInitStatus;

/* Single-threaded startup only. Storage belongs to the library instance. No
 * allocations, locks, global shared registry or DSO loader. Entries added while
 * a phase is running join that run. A completed phase is never run again. */
bool lq_init_registry(LqInitRegistry *, LqInitEntry *storage, size_t capacity);
LqInitStatus lq_init_add(LqInitRegistry *, LqInitFunction, unsigned phase);
LqInitStatus lq_init_run(LqInitRegistry *, unsigned phase);
#ifdef __cplusplus
}
#endif
#endif
