/* Finite digital GPIO experiment; no analogue pin solver or AF/fuse model.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_AVR_GPIO_H
#define LQ_AVR_GPIO_H
#include "prototype.h"
typedef struct LqAvrGpio {
    uint8_t mask[5],ddr[5],port[5],external_mask[5],external_level[5];
    unsigned ports; /* B,C,D[,E,F] */
    uint64_t last_cycle;
    bool observed;
} LqAvrGpio;
int lq_avr_gpio_init(LqAvrGpio*,const char*);
int lq_avr_gpio_inputs(LqAvrGpio*,unsigned,uint8_t,uint8_t);
int lq_avr_gpio_read(void*,uint16_t,uint64_t,uint8_t*);
int lq_avr_gpio_write(void*,uint16_t,uint8_t,uint64_t);
/* Floating inputs without pullup read zero by deterministic test policy.
 * External drive on output pins is refused, not an electrical contention model.
 * Pullups are local PORT bits; MCUCR/PUD and alternate functions are absent. */
#endif
