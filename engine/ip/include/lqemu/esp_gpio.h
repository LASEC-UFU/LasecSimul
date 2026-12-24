/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ESP_GPIO_H
#define LQEMU_ESP_GPIO_H
#include "esp_irq.h"
#ifdef __cplusplus
extern "C" {
#endif
enum {LQ_ESP_GPIO_MAX_PINS=49};
typedef struct LqEspGpioLayout {
    uint32_t base,mux_base,pin_offset,out_matrix_offset;
    unsigned pins,gpio_function;
    uint64_t latch_mask,present,output_capable;
} LqEspGpioLayout;
typedef struct LqEspGpio {
    uint64_t output,enable,raw,input,status;
    uint32_t pin[LQ_ESP_GPIO_MAX_PINS],mux[LQ_ESP_GPIO_MAX_PINS],out_matrix[LQ_ESP_GPIO_MAX_PINS];
    unsigned model;
} LqEspGpio;
typedef struct LqEspGpioPad {bool enabled,high;unsigned pull;} LqEspGpioPad;
bool lq_esp_gpio_layout(unsigned model,LqEspGpioLayout *);
/* Deterministic cold firmware profile: output/enable/status/config zero,
 * simple-output selector 256, IO_MUX zero. Not a ROM/bootloader preset or
 * a claim about unspecified LX6 power-on bits, straps, RTC/USB ownership. */
bool lq_esp_gpio_init(LqEspGpio *,unsigned model);
uint32_t lq_esp_gpio_mux_address(unsigned model,unsigned pin);
LqEspGpioPad lq_esp_gpio_pad(const LqEspGpio *,unsigned pin);
/* Only accepted/converged electrical samples may call this function. */
bool lq_esp_gpio_sample(LqEspGpio *,uint64_t pads);
/* Normal/NMI GPIO source levels for the selected CPU. LX6 has per-CPU
 * enables; LX7 broadcasts the shared GPIO source into both CPU matrices. */
unsigned lq_esp_gpio_irqs(const LqEspGpio *,unsigned cpu);
bool lq_esp_gpio_read(const LqEspGpio *,uint32_t address,uint32_t *);
/* Aligned 32-bit only. Unknown registers, unsupported wake/synchronizer/
 * SDIO routes and output selectors other than simple GPIO are refused
 * without mutation. Other IO_MUX functions are disconnected in this profile.
 * Level reassertion is logical at an accepted boundary, not APB-cycle exact. */
bool lq_esp_gpio_write(LqEspGpio *,uint32_t address,uint32_t value);
#ifdef __cplusplus
}
#endif
#endif
