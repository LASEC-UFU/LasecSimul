/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/init_registry.h"
#include <string.h>

bool lq_init_registry(LqInitRegistry *r, LqInitEntry *storage, size_t capacity) {
    if (!r || !storage || !capacity) return false;
    memset(r, 0, sizeof(*r));
    r->entries = storage;
    r->capacity = capacity;
    return true;
}
LqInitStatus lq_init_add(LqInitRegistry *r, LqInitFunction fn, unsigned phase) {
    if (!r || !r->entries || !fn || phase >= LQ_INIT_PHASES) return LQ_INIT_ARGUMENT;
    if (r->count == r->capacity) return LQ_INIT_FULL;
    r->entries[r->count].function = fn;
    r->entries[r->count++].phase = phase;
    return LQ_INIT_OK;
}
LqInitStatus lq_init_run(LqInitRegistry *r, unsigned phase) {
    if (!r || !r->entries || phase >= LQ_INIT_PHASES) return LQ_INIT_ARGUMENT;
    uint32_t bit = 1u << phase;
    if (r->active & bit) return LQ_INIT_REENTRANT;
    if (r->finished & bit) return LQ_INIT_OK;
    r->active |= bit;
    for (size_t at = 0; at < r->count; ++at)
        if (r->entries[at].phase == phase) r->entries[at].function();
    r->active &= ~bit;
    r->finished |= bit;
    return LQ_INIT_OK;
}
