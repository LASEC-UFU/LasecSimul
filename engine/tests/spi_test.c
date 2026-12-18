/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/spi.h"
#include <stdio.h>
static int failures;
#define CHECK(x) do { if (!(x)) { if (failures++ < 10) fprintf(stderr, "%d: %s\n", __LINE__, #x); } } while (0)
typedef struct Probe { uint32_t reply, output; unsigned calls, changes; bool *stored, previous, requested; } Probe;
static uint32_t transfer(void *opaque, uint32_t output) { Probe *p = opaque; p->output = output; ++p->calls; return p->reply; }
static void changed(void *opaque, bool level) { Probe *p = opaque; p->previous = *p->stored; p->requested = level; ++p->changes; }
int main(void) {
    for (unsigned mode = 0; mode < 3; ++mode) for (unsigned level = 0; level < 2; ++level) for (unsigned raw = 0; raw < 2; ++raw) {
        Probe p = {0}; p.reply = 0xfedcba98;
        LqSpiTarget target = {&p, transfer, (LqSpiSelect)mode, level != 0, raw != 0};
        LqSpiFrame f; lq_spi_frame_begin(&f, 0x12345678);
        lq_spi_frame_target(&f, &target);
        bool selected = raw || mode == 0 || (mode == 1 ? !level : level);
        CHECK(p.calls == (unsigned)selected && f.responders == (unsigned)selected && f.input == (selected ? p.reply : 0));
        if (selected) CHECK(p.output == 0x12345678);
    }
    for (unsigned mask = 0; mask < 256; ++mask) {
        Probe p[8] = {{0}}; LqSpiFrame f; lq_spi_frame_begin(&f, mask);
        unsigned count = 0;
        for (unsigned i = 0; i < 8; ++i) {
            p[i].reply = 1u << i;
            LqSpiTarget target = {&p[i], transfer, LQ_SPI_ACTIVE_HIGH, (mask & (1u << i)) != 0, false};
            lq_spi_frame_target(&f, &target); count += (mask >> i) & 1;
        }
        CHECK(f.input == mask && f.responders == count);
    }
    bool level = false; Probe p = {0}; p.stored = &level;
    CHECK(!lq_spi_set_level(&level, false, changed, &p) && p.changes == 0);
    CHECK(lq_spi_set_level(&level, true, changed, &p) && p.changes == 1 && !p.previous && p.requested && level);
    CHECK(!lq_spi_set_level(&level, true, changed, &p) && p.changes == 1);
    CHECK(lq_spi_set_level(&level, false, NULL, NULL) && !level);
    printf("SPI frames: %d failures\n", failures);
    return failures != 0;
}
