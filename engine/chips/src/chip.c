/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/chip.h"
#include <string.h>

static const unsigned words[LQ_CHIP_SECTIONS] = {4, 6, 5, 6, 3, 5, 4, 7, 3, 3};
uint32_t lq_chip_word(const uint8_t *p, unsigned word) {
    if (!p) return 0;
    p += (size_t)word * 4;
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
uint32_t lq_chip_count(const LqChipView *v, LqChipSection s) {
    return v && v->image && s >= LQ_CHIP_CPU && s <= LQ_CHIP_SOURCE ? v->sections[s - 1].count : 0;
}
const uint8_t *lq_chip_record(const LqChipView *v, LqChipSection s, uint32_t i) {
    if (i >= lq_chip_count(v, s)) return NULL;
    return v->image + v->sections[s - 1].offset + (size_t)i * v->sections[s - 1].stride;
}
const char *lq_chip_string(const LqChipView *v, uint32_t off) {
    if (!v || !v->image || off >= v->string_bytes) return NULL;
    /* A string reference must point to its start, not inside another string. */
    if (off && v->image[v->strings + off - 1] != 0) return NULL;
    const char *s = (const char *)v->image + v->strings + off;
    return memchr(s, 0, v->string_bytes - off) ? s : NULL;
}
const char *lq_chip_name(const LqChipView *v) { return v ? lq_chip_string(v, v->name) : NULL; }
static bool str(const LqChipView *v, const uint8_t *r, unsigned w) {
    const char *s = lq_chip_string(v, lq_chip_word(r, w));
    return s && *s;
}
static bool ref(const LqChipView *v, LqChipSection s, uint32_t i) { return i < lq_chip_count(v, s); }
static bool chip_access(uint32_t a) { return a && a <= 7 && (a & 1 || a == 2); }
static bool span(uint32_t base, uint32_t size) { return size && (uint64_t)base + size <= UINT64_C(0x100000000); }

bool lq_chip_open(LqChipView *out, const void *image, size_t size) {
    LqChipView v = {0};
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!image || size < 32 + LQ_CHIP_SECTIONS * 16 || size > UINT32_MAX) return false;
    const uint8_t *p = image;
    uint32_t version = lq_chip_word(p, 2);
    const char *magic = version == 1 ? "LQCHIP1\0" : version == 2 ? "LQCHIP2\0" : "LQCHIP3\0";
    if ((version < 1 || version > 3) || memcmp(p, magic, 8) || lq_chip_word(p, 3) != size ||
        lq_chip_word(p, 4) != LQ_CHIP_SECTIONS) return false;
    v.image = p;
    v.size = size;
    v.version = version;
    v.strings = lq_chip_word(p, 5);
    v.string_bytes = lq_chip_word(p, 6);
    v.name = lq_chip_word(p, 7);
    if (!v.string_bytes || v.strings > size || v.string_bytes != size - v.strings ||
        p[v.strings] != 0 || p[size - 1] != 0) return false;
    uint64_t end = 32 + LQ_CHIP_SECTIONS * 16;
    for (unsigned s = 0; s < LQ_CHIP_SECTIONS; ++s) {
        const uint8_t *d = p + 32 + s * 16;
        uint32_t kind = lq_chip_word(d, 0), stride = lq_chip_word(d, 1), off = lq_chip_word(d, 2), count = lq_chip_word(d, 3);
        /* Canonical layout rejects aliases/overlaps and multiplication overflow. */
        unsigned expected_words = s == LQ_CHIP_REGISTER - 1 && version >= 2 ? 10 :
                                  s == LQ_CHIP_CPU - 1 && version == 3 ? 5 : words[s];
        if (kind != s + 1 || stride != expected_words * 4 || off != end) return false;
        end += (uint64_t)count * stride;
        if (end > v.strings) return false;
        v.sections[s].offset = off;
        v.sections[s].stride = stride;
        v.sections[s].count = count;
    }
    if (end != v.strings || !lq_chip_name(&v) || !*lq_chip_name(&v) || lq_chip_count(&v, LQ_CHIP_CPU) != 1 ||
        !lq_chip_count(&v, LQ_CHIP_CLOCK) || !lq_chip_count(&v, LQ_CHIP_MEMORY) ||
        (version != 3 && !lq_chip_count(&v, LQ_CHIP_PERIPHERAL))) return false;
    const uint8_t *cpu = lq_chip_record(&v, LQ_CHIP_CPU, 0);
    uint32_t irq_lines = lq_chip_word(cpu, 3);
    if (!str(&v, cpu, 0) || !str(&v, cpu, 1) || !lq_chip_word(cpu, 2) || !irq_lines || irq_lines > 65536) return false;
    if (version == 3 && lq_chip_word(cpu, 4) > 8) return false;
    for (uint32_t i = 0; i < lq_chip_count(&v, LQ_CHIP_CLOCK); ++i) {
        const uint8_t *r = lq_chip_record(&v, LQ_CHIP_CLOCK, i);
        if (!str(&v, r, 0) || !lq_chip_word(r, 2) || !lq_chip_word(r, 3) || !lq_chip_word(r, 4)) return false;
        uint32_t at = i, steps = 0;
        while (at != LQ_CHIP_NONE) {
            if (!ref(&v, LQ_CHIP_CLOCK, at) || ++steps > lq_chip_count(&v, LQ_CHIP_CLOCK)) return false;
            at = lq_chip_word(lq_chip_record(&v, LQ_CHIP_CLOCK, at), 1);
        }
    }
    for (uint32_t i = 0; i < lq_chip_count(&v, LQ_CHIP_MEMORY); ++i) {
        const uint8_t *r = lq_chip_record(&v, LQ_CHIP_MEMORY, i);
        uint32_t kind = lq_chip_word(r, 4), alias = lq_chip_word(r, 5);
        if (!str(&v, r, 0) || !span(lq_chip_word(r, 1), lq_chip_word(r, 2)) || !chip_access(lq_chip_word(r, 3)) || kind < 1 || kind > 4) return false;
        if ((kind == 4) != (alias != LQ_CHIP_NONE)) return false;
        if (kind == 4) {
            const uint8_t *target = lq_chip_record(&v, LQ_CHIP_MEMORY, alias);
            if (!target || lq_chip_word(target, 4) == 4 || lq_chip_word(target, 2) < lq_chip_word(r, 2) ||
                lq_chip_word(target, 3) != lq_chip_word(r, 3)) return false;
        }
    }
    for (uint32_t i = 0; i < lq_chip_count(&v, LQ_CHIP_PERIPHERAL); ++i) {
        const uint8_t *r = lq_chip_record(&v, LQ_CHIP_PERIPHERAL, i);
        if (!str(&v, r, 0) || !str(&v, r, 1) || !str(&v, r, 2) || !span(lq_chip_word(r, 3), lq_chip_word(r, 4)) ||
            !ref(&v, LQ_CHIP_CLOCK, lq_chip_word(r, 5))) return false;
    }
    for (unsigned s = LQ_CHIP_IRQ; s <= LQ_CHIP_SOURCE; ++s) {
        for (uint32_t i = 0; i < lq_chip_count(&v, (LqChipSection)s); ++i) {
            const uint8_t *r = lq_chip_record(&v, (LqChipSection)s, i);
            if (s != LQ_CHIP_SOURCE && s != LQ_CHIP_PIN && !ref(&v, LQ_CHIP_PERIPHERAL, lq_chip_word(r, 0))) return false;
            switch (s) {
            case LQ_CHIP_IRQ:
                if (lq_chip_word(r, 1) >= irq_lines || !str(&v, r, 2)) return false;
                break;
            case LQ_CHIP_DMA:
                if (!str(&v, r, 1) || !ref(&v, LQ_CHIP_PERIPHERAL, lq_chip_word(r, 2)) || lq_chip_word(r, 3) > 255 || lq_chip_word(r, 4) > 255) return false;
                break;
            case LQ_CHIP_PIN:
                if (!str(&v, r, 0)) return false;
                if (lq_chip_word(r, 1) == LQ_CHIP_NONE && lq_chip_word(r, 2) == LQ_CHIP_NONE && !lq_chip_word(r, 3)) break;
                if (lq_chip_word(r, 1) > 255 || !ref(&v, LQ_CHIP_PERIPHERAL, lq_chip_word(r, 2)) || !str(&v, r, 3)) return false;
                break;
            case LQ_CHIP_REGISTER: {
                const uint8_t *owner = lq_chip_record(&v, LQ_CHIP_PERIPHERAL, lq_chip_word(r, 0));
                uint32_t width = lq_chip_word(r, 3), off = lq_chip_word(r, 2);
                if (!str(&v, r, 1) || (width != 8 && width != 16 && width != 32) || !chip_access(lq_chip_word(r, 5)) ||
                    off % (width / 8) || (uint64_t)off + width / 8 > lq_chip_word(owner, 4)) return false;
                if (width < 32 && (lq_chip_word(r, 4) >> width || lq_chip_word(r, 6) >> width)) return false;
                if (version >= 2) {
                    uint32_t clear = lq_chip_word(r, 7), set = lq_chip_word(r, 8), rc = lq_chip_word(r, 9);
                    if ((clear & set) || ((clear | set) & ~lq_chip_word(r, 6)) ||
                        ((clear | set) && !(lq_chip_word(r, 5) & 2)) || (rc && !(lq_chip_word(r, 5) & 1))) return false;
                    if (width < 32 && ((clear | set | rc) >> width)) return false;
                }
                break;
            }
            case LQ_CHIP_PARAMETER: if (!str(&v, r, 1)) return false; break;
            case LQ_CHIP_SOURCE: if (!str(&v, r, 0) || !str(&v, r, 1) || !str(&v, r, 2)) return false; break;
            default: return false;
            }
        }
    }
    /* Check the address map independently of the compiler: a corrupted image
     * must not turn two devices into owners of the same byte. */
    for (uint32_t i = 0; i < lq_chip_count(&v, LQ_CHIP_REGISTER); ++i) {
        const uint8_t *a = lq_chip_record(&v, LQ_CHIP_REGISTER, i);
        for (uint32_t j = 0; j < i; ++j) {
            const uint8_t *b = lq_chip_record(&v, LQ_CHIP_REGISTER, j);
            if (lq_chip_word(a, 0) == lq_chip_word(b, 0) &&
                (uint64_t)lq_chip_word(a, 2) < (uint64_t)lq_chip_word(b, 2) + lq_chip_word(b, 3) / 8 &&
                (uint64_t)lq_chip_word(b, 2) < (uint64_t)lq_chip_word(a, 2) + lq_chip_word(a, 3) / 8) return false;
        }
    }
    uint64_t total = (uint64_t)lq_chip_count(&v, LQ_CHIP_MEMORY) + lq_chip_count(&v, LQ_CHIP_PERIPHERAL);
    for (uint64_t i = 0; i < total; ++i) {
        unsigned mi = i < lq_chip_count(&v, LQ_CHIP_MEMORY);
        const uint8_t *a = lq_chip_record(&v, mi ? LQ_CHIP_MEMORY : LQ_CHIP_PERIPHERAL,
                                        (uint32_t)(mi ? i : i - lq_chip_count(&v, LQ_CHIP_MEMORY)));
        uint32_t base = lq_chip_word(a, mi ? 1 : 3), len = lq_chip_word(a, mi ? 2 : 4);
        for (uint64_t j = 0; j < i; ++j) {
            unsigned mj = j < lq_chip_count(&v, LQ_CHIP_MEMORY);
            const uint8_t *b = lq_chip_record(&v, mj ? LQ_CHIP_MEMORY : LQ_CHIP_PERIPHERAL,
                                            (uint32_t)(mj ? j : j - lq_chip_count(&v, LQ_CHIP_MEMORY)));
            uint32_t other = lq_chip_word(b, mj ? 1 : 3), size_b = lq_chip_word(b, mj ? 2 : 4);
            if ((uint64_t)base < (uint64_t)other + size_b && (uint64_t)other < (uint64_t)base + len) return false;
        }
    }
    *out = v;
    return true;
}
