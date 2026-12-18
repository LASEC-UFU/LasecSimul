/* Independently implemented synchronous SPI frame rules.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/spi.h"
#include <limits.h>
void lq_spi_frame_begin(LqSpiFrame *frame, uint32_t output) {
    frame->output = output; frame->input = 0; frame->responders = 0;
}
void lq_spi_frame_target(LqSpiFrame *frame, const LqSpiTarget *target) {
    bool selected = target->raw || target->polarity == LQ_SPI_ALWAYS ||
                    (target->polarity == LQ_SPI_ACTIVE_HIGH && target->level) ||
                    (target->polarity == LQ_SPI_ACTIVE_LOW && !target->level);
    if (selected && target->transfer) {
        frame->input |= target->transfer(target->opaque, frame->output);
        if (frame->responders < UINT_MAX) ++frame->responders;
    }
}
bool lq_spi_set_level(bool *stored, bool level, LqSpiSelectChanged changed, void *opaque) {
    bool differs = *stored != level;
    if (differs && changed) changed(opaque, level);
    *stored = level;
    return differs;
}
