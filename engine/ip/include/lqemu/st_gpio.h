/* STM32 GPIO v1, independently implemented from RM0090 section 8.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ST_GPIO_H
#define LQEMU_ST_GPIO_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqStGpioConfig { uint32_t moder, ospeedr, pupdr; } LqStGpioConfig;
typedef struct LqStGpio {
    LqStGpioConfig reset;
    uint32_t moder, otyper, ospeedr, pupdr, odr, afr[2];
    uint16_t pads, lock_bits;
    unsigned lock_step;
    bool locked;
} LqStGpio;
typedef struct LqStGpioPad { bool enabled, high; unsigned pull; } LqStGpioPad;
void lq_st_gpio_init(LqStGpio *, LqStGpioConfig);
/* Peripheral reset preserves external pad levels, clears configuration lock. */
void lq_st_gpio_reset(LqStGpio *);
void lq_st_gpio_input(LqStGpio *, unsigned pin, bool level);
LqStGpioPad lq_st_gpio_pad(const LqStGpio *, unsigned pin);
/* Aligned byte/halfword/word access within a register. LCKR requires a word.
 * Unknown offsets/invalid accesses return false without changing state.
 * Clock/reset gating, AF producers and EXTI belong to the SoC, not this IP. */
bool lq_st_gpio_read(LqStGpio *, uint32_t offset, unsigned size, uint32_t *value);
bool lq_st_gpio_write(LqStGpio *, uint32_t offset, unsigned size, uint32_t value);
#ifdef __cplusplus
}
#endif
#endif
