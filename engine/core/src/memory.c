/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/memory.h"
#include <stdlib.h>
#include <string.h>

#define PAGE 4096u
#define FANOUT 1024u
typedef struct Cell { const LqMmioDevice *device; LqRegister *reg; } Cell;
typedef struct Page { uint8_t *host, *backing; Cell *cells; unsigned access, used, limit; } Page;
typedef struct Table { Page pages[FANOUT]; } Table;
struct LqMemory {
    Table *directory[FANOUT];
    struct { uint32_t alias, target, size; } bitband[2];
    unsigned bands;
};

static bool range(uint32_t base, uint64_t size) { return size && size <= UINT64_C(0x100000000) - base; }
static bool permission(unsigned a) { return a && !(a & ~7u); }
static Page *page(LqMemory *m, uint32_t address) {
    Table *t = m->directory[address >> 22];
    return t ? &t->pages[(address >> 12) & (FANOUT - 1)] : NULL;
}
static bool overlaps(uint32_t a, uint64_t size_a, uint32_t b, uint64_t size_b) {
    return (uint64_t)a < (uint64_t)b + size_b && (uint64_t)b < (uint64_t)a + size_a;
}
static bool band_conflict(const LqMemory *m, uint32_t base, uint32_t size) {
    for (unsigned i = 0; i < m->bands; ++i)
        if (overlaps(base, size, m->bitband[i].alias, (uint64_t)m->bitband[i].size * 32)) return true;
    return false;
}
/* Allocate all directories before modifying mappings. Empty directories left
 * by allocation failure are harmless and are reclaimed by destroy(). */
static bool tables(LqMemory *m, uint32_t base, uint32_t size) {
    unsigned first = base >> 22, last = (uint32_t)((uint64_t)base + size - 1) >> 22;
    for (unsigned i = first; i <= last; ++i)
        if (!m->directory[i] && !(m->directory[i] = calloc(1, sizeof(Table)))) return false;
    return true;
}
LqMemory *lq_memory_create(void) { return calloc(1, sizeof(LqMemory)); }
void lq_memory_destroy(LqMemory *m) {
    if (!m) return;
    for (unsigned i = 0; i < FANOUT; ++i) {
        Table *t = m->directory[i];
        if (!t) continue;
        for (unsigned j = 0; j < FANOUT; ++j) free(t->pages[j].cells);
        free(t);
    }
    free(m);
}
LqMemStatus lq_memory_map_direct(LqMemory *m, uint32_t base, uint32_t size, void *host, unsigned access) {
    if (!m || !host || !range(base, size) || (base % PAGE) || !permission(access)) return LQ_MEM_ARGUMENT;
    if (band_conflict(m, base, size)) return LQ_MEM_CONFLICT;
    for (uint64_t at = base; at < (uint64_t)base + size; at += PAGE) {
        Page *p = page(m, (uint32_t)at);
        if (p && (p->host || p->used)) return LQ_MEM_CONFLICT;
    }
    if (!tables(m, base, size)) return LQ_MEM_NO_MEMORY;
    for (uint64_t at = base; at < (uint64_t)base + size; at += PAGE) {
        Page *p = page(m, (uint32_t)at);
        free(p->cells);
        p->cells = NULL;
        p->host = (uint8_t *)host + (size_t)(at - base);
        p->backing = host;
        p->access = access;
        p->limit = (uint64_t)base + size - at < PAGE ? (unsigned)((uint64_t)base + size - at) : PAGE;
    }
    return LQ_MEM_OK;
}
LqMemStatus lq_memory_map_alias(LqMemory *m, uint32_t base, uint32_t size, uint32_t target) {
    if (!m || !range(base, size) || !range(target, size) || (base % PAGE) || (target % PAGE)) return LQ_MEM_ARGUMENT;
    if (band_conflict(m, base, size)) return LQ_MEM_CONFLICT;
    for (uint64_t off = 0; off < size; off += PAGE) {
        Page *p = page(m, base + (uint32_t)off), *t = page(m, target + (uint32_t)off);
        if (p && (p->host || p->used)) return LQ_MEM_CONFLICT;
        const unsigned needed = size - off < PAGE ? (unsigned)(size - off) : PAGE;
        if (!t || !t->host || t->limit < needed) return LQ_MEM_UNMAPPED;
    }
    if (!tables(m, base, size)) return LQ_MEM_NO_MEMORY;
    for (uint64_t off = 0; off < size; off += PAGE) {
        Page *p = page(m, base + (uint32_t)off);
        free(p->cells);
        *p = *page(m, target + (uint32_t)off);
        if (size - off < p->limit) p->limit = (unsigned)(size - off);
    }
    return LQ_MEM_OK;
}
LqMemStatus lq_memory_map_device(LqMemory *m, const LqMmioDevice *d) {
    if (!m || !d || !range(d->base, d->size)) return LQ_MEM_ARGUMENT;
    if (band_conflict(m, d->base, d->size)) return LQ_MEM_CONFLICT;
    for (uint64_t at = d->base; at < (uint64_t)d->base + d->size; ++at) {
        Page *p = page(m, (uint32_t)at);
        if (p && (p->host || (p->cells && p->cells[at % PAGE].device))) return LQ_MEM_CONFLICT;
    }
    if (!tables(m, d->base, d->size)) return LQ_MEM_NO_MEMORY;
    for (uint64_t at = d->base & ~(uint64_t)(PAGE - 1); at < (uint64_t)d->base + d->size; at += PAGE) {
        Page *p = page(m, (uint32_t)at);
        if (!p->cells && !(p->cells = calloc(PAGE, sizeof(Cell)))) return LQ_MEM_NO_MEMORY;
    }
    for (uint64_t at = d->base; at < (uint64_t)d->base + d->size; ++at) {
        Page *p = page(m, (uint32_t)at);
        p->cells[at % PAGE].device = d;
        ++p->used;
    }
    return LQ_MEM_OK;
}
LqMemStatus lq_memory_unmap_device(LqMemory *m, const LqMmioDevice *d) {
    if (!m || !d || !range(d->base, d->size)) return LQ_MEM_ARGUMENT;
    for (uint64_t at = d->base; at < (uint64_t)d->base + d->size; ++at) {
        Page *p = page(m, (uint32_t)at);
        if (!p || !p->cells || p->cells[at % PAGE].device != d) return LQ_MEM_UNMAPPED;
    }
    for (uint64_t at = d->base; at < (uint64_t)d->base + d->size; ++at) {
        Page *p = page(m, (uint32_t)at);
        p->cells[at % PAGE] = (Cell){0};
        --p->used;
    }
    for (uint64_t at = d->base & ~(uint64_t)(PAGE - 1); at < (uint64_t)d->base + d->size; at += PAGE) {
        Page *p = page(m, (uint32_t)at);
        if (!p->used) { free(p->cells); p->cells = NULL; }
    }
    return LQ_MEM_OK;
}
LqMemStatus lq_memory_map_register(LqMemory *m, LqRegister *r) {
    if (!m || !r || (r->width != 8 && r->width != 16 && r->width != 32) || !permission(r->access) ||
        r->address % (r->width / 8) || !range(r->address, r->width / 8) || (r->w1c & r->w1s) ||
        ((r->w1c | r->w1s) & ~r->writable)) return LQ_MEM_ARGUMENT;
    uint32_t bits = r->width == 32 ? UINT32_MAX : (1u << r->width) - 1;
    if ((r->value | r->reset | r->writable | r->w1c | r->w1s | r->read_clear) & ~bits) return LQ_MEM_ARGUMENT;
    const LqMmioDevice *owner = NULL;
    for (unsigned i = 0; i < r->width / 8; ++i) {
        Page *p = page(m, r->address + i);
        if (!p || !p->cells || !p->cells[(r->address + i) % PAGE].device) return LQ_MEM_UNMAPPED;
        Cell *c = &p->cells[(r->address + i) % PAGE];
        if (c->reg || (owner && owner != c->device)) return LQ_MEM_CONFLICT;
        owner = c->device;
    }
    for (unsigned i = 0; i < r->width / 8; ++i)
        page(m, r->address + i)->cells[(r->address + i) % PAGE].reg = r;
    return LQ_MEM_OK;
}
LqMemStatus lq_memory_map_bitband(LqMemory *m, uint32_t alias, uint32_t target, uint32_t size) {
    if (!m || m->bands == 2 || alias % PAGE || !range(target, size) || !range(alias, (uint64_t)size * 32)) return LQ_MEM_ARGUMENT;
    if (overlaps(alias, (uint64_t)size * 32, target, size)) return LQ_MEM_CONFLICT;
    for (unsigned i = 0; i < m->bands; ++i)
        if (overlaps(alias, (uint64_t)size * 32, m->bitband[i].alias, (uint64_t)m->bitband[i].size * 32) ||
            overlaps(target, size, m->bitband[i].alias, (uint64_t)m->bitband[i].size * 32) ||
            overlaps(alias, (uint64_t)size * 32, m->bitband[i].target, m->bitband[i].size)) return LQ_MEM_CONFLICT;
    for (uint64_t at = alias; at < (uint64_t)alias + (uint64_t)size * 32; at += PAGE) {
        Page *p = page(m, (uint32_t)at);
        if (p && (p->host || p->used)) return LQ_MEM_CONFLICT;
    }
    m->bitband[m->bands].alias = alias;
    m->bitband[m->bands].target = target;
    m->bitband[m->bands++].size = size;
    return LQ_MEM_OK;
}
void *lq_memory_host(LqMemory *m, uint32_t a, size_t size, unsigned access) {
    if (!m || !range(a, size) || !permission(access)) return NULL;
    Page *first = page(m, a);
    if (!first || !first->host || (first->access & access) != access) return NULL;
    const unsigned offset = a % PAGE;
    const size_t first_size = size < PAGE - offset ? size : PAGE - offset;
    if (offset >= first->limit || first_size > first->limit - offset) return NULL;
    uint8_t *host = first->host + offset;
    for (uint64_t at = (uint64_t)(a & ~(PAGE - 1)) + PAGE; at < (uint64_t)a + size; at += PAGE) {
        Page *p = page(m, (uint32_t)at);
        const size_t needed = (uint64_t)a + size - at < PAGE ? (size_t)((uint64_t)a + size - at) : PAGE;
        if (!p || !p->host || p->limit < needed || p->backing != first->backing || (p->access & access) != access ||
            (uintptr_t)p->host != (uintptr_t)host + (size_t)(at - a)) return NULL;
    }
    return host;
}
LqMemStatus lq_memory_translate(LqMemory *m, uint32_t a, size_t size, unsigned access, void **host) {
    if (!host) return LQ_MEM_ARGUMENT;
    *host = NULL;
    if (!m || !range(a, size) || !permission(access)) return LQ_MEM_ARGUMENT;
    for (unsigned i = 0; i < m->bands; ++i) {
        if ((uint64_t)a >= m->bitband[i].alias && (uint64_t)a < (uint64_t)m->bitband[i].alias + (uint64_t)m->bitband[i].size * 32) {
            if (access & LQ_ACCESS_EXEC) return LQ_MEM_DENIED;
            if (size != 4 || a % 4) return LQ_MEM_ALIGNMENT;
            void *target;
            return lq_memory_translate(m, m->bitband[i].target + (a - m->bitband[i].alias) / 32, 1, access, &target);
        }
    }
    Page *p = page(m, a);
    if (!p) return LQ_MEM_UNMAPPED;
    if (p->host) {
        *host = lq_memory_host(m, a, size, access);
        return *host ? LQ_MEM_OK : LQ_MEM_DENIED;
    }
    if (!p->cells || !p->cells[a % PAGE].device) return LQ_MEM_UNMAPPED;
    if (access & LQ_ACCESS_EXEC) return LQ_MEM_DENIED;
    if (size != 1 && size != 2 && size != 4) return LQ_MEM_ARGUMENT;
    if (a % size) return LQ_MEM_ALIGNMENT;
    Cell *first = &p->cells[a % PAGE];
    for (size_t i = 1; i < size; ++i) {
        Page *next = page(m, a + (uint32_t)i);
        if (!next || !next->cells || next->cells[(a + i) % PAGE].device != first->device ||
            next->cells[(a + i) % PAGE].reg != first->reg) return LQ_MEM_UNMAPPED;
    }
    if (first->reg) return (first->reg->access & access) == access ? LQ_MEM_OK : LQ_MEM_DENIED;
    if ((access & LQ_ACCESS_READ) && !first->device->read) return LQ_MEM_DENIED;
    if ((access & LQ_ACCESS_WRITE) && !first->device->write) return LQ_MEM_DENIED;
    return LQ_MEM_OK;
}
static uint32_t size_mask(unsigned size) { return size == 4 ? UINT32_MAX : (1u << (size * 8)) - 1; }
static LqMemStatus access_at(LqMemory *m, uint32_t a, unsigned size, uint32_t *value, uint32_t mask,
                            uint64_t cycle, bool write, LqMmioResult *result) {
    Page *p = page(m, a);
    unsigned permission_bit = write ? LQ_ACCESS_WRITE : LQ_ACCESS_READ;
    if (!p) return LQ_MEM_UNMAPPED;
    if (p->host) {
        uint8_t *host = lq_memory_host(m, a, size, permission_bit);
        if (!host) return LQ_MEM_DENIED;
        if (!write) {
            *value = 0;
            for (unsigned i = 0; i < size; ++i) *value |= (uint32_t)host[i] << (8 * i);
        } else {
            for (unsigned i = 0; i < size; ++i) {
                uint8_t bits = (uint8_t)(mask >> (8 * i));
                host[i] = (host[i] & (uint8_t)~bits) | ((uint8_t)(*value >> (8 * i)) & bits);
            }
        }
        return LQ_MEM_OK;
    }
    if (!p->cells) return LQ_MEM_UNMAPPED;
    if (a % size) return LQ_MEM_ALIGNMENT;
    Cell *c = &p->cells[a % PAGE];
    if (!c->device) return LQ_MEM_UNMAPPED;
    for (unsigned i = 1; i < size; ++i) {
        Page *next = page(m, a + i);
        if (!next || !next->cells || next->cells[(a + i) % PAGE].device != c->device ||
            next->cells[(a + i) % PAGE].reg != c->reg) return LQ_MEM_UNMAPPED;
    }
    if (c->reg) {
        LqRegister *r = c->reg;
        if (!(r->access & permission_bit)) return LQ_MEM_DENIED;
        unsigned shift = (a - r->address) * 8;
        uint32_t selected = mask << shift;
        if (!write) {
            *value = (r->value >> shift) & size_mask(size);
            r->value &= ~(r->read_clear & selected);
        } else {
            uint32_t data = *value << shift;
            uint32_t ordinary = r->writable & selected & ~(r->w1c | r->w1s);
            r->value = (r->value & ~ordinary) | (data & ordinary);
            r->value &= ~(data & r->w1c & selected);
            r->value |= data & r->w1s & selected;
        }
        return LQ_MEM_OK;
    }
    if (write) {
        if (!c->device->write) return LQ_MEM_DENIED;
        c->device->write(c->device->opaque, a, *value, mask, size, cycle, result);
    } else {
        if (!c->device->read) return LQ_MEM_DENIED;
        *value = c->device->read(c->device->opaque, a, size, cycle, result) & size_mask(size);
    }
    return LQ_MEM_OK;
}
static LqMemStatus access_memory(LqMemory *m, uint32_t a, uint32_t *value, unsigned size,
                                uint64_t cycle, bool write, LqMmioResult *result) {
    LqMmioResult unused = {0};
    if (!result) result = &unused;
    *result = unused;
    if (!m || !value || (size != 1 && size != 2 && size != 4) || !range(a, size)) return LQ_MEM_ARGUMENT;
    for (unsigned i = 0; i < m->bands; ++i) {
        if ((uint64_t)a >= m->bitband[i].alias && (uint64_t)a < (uint64_t)m->bitband[i].alias + (uint64_t)m->bitband[i].size * 32) {
            if (size != 4 || a % 4) return LQ_MEM_ALIGNMENT;
            uint32_t offset = a - m->bitband[i].alias, bit = 1u << ((offset / 4) % 8);
            uint32_t data = write && (*value & 1u) ? bit : 0;
            LqMemStatus status = access_at(m, m->bitband[i].target + offset / 32, 1, &data, bit, cycle, write, result);
            if (!write && status == LQ_MEM_OK) *value = (data & bit) != 0;
            return status;
        }
    }
    return access_at(m, a, size, value, size_mask(size), cycle, write, result);
}
LqMemStatus lq_memory_read(LqMemory *m, uint32_t a, unsigned size, uint64_t cycle, uint32_t *value, LqMmioResult *result) {
    return access_memory(m, a, value, size, cycle, false, result);
}
LqMemStatus lq_memory_write(LqMemory *m, uint32_t a, uint32_t value, unsigned size, uint64_t cycle, LqMmioResult *result) {
    return access_memory(m, a, &value, size, cycle, true, result);
}
void lq_register_reset(LqRegister *r) { if (r) r->value = r->reset; }
