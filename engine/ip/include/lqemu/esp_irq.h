/* ESP32/LX6 and ESP32-S3/LX7 interrupt matrix and four software sources.
 * Register facts: Espressif TRMs, ESP-IDF soc register headers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ESP_IRQ_H
#define LQEMU_ESP_IRQ_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum {LQ_ESP_IRQ_LX6=1,LQ_ESP_IRQ_LX7=2,LQ_ESP_IRQ_MAX_SOURCES=99};
typedef struct LqEspIrqLayout {
    uint32_t software,map[2],status[2];
    unsigned sources,status_words,software_source;
} LqEspIrqLayout;
typedef struct LqEspIrq {
    uint8_t route[2][LQ_ESP_IRQ_MAX_SOURCES];
    uint32_t inputs[2][4];
    uint8_t model,software;
} LqEspIrq;
bool lq_esp_irq_layout(unsigned model,LqEspIrqLayout *);
bool lq_esp_irq_init(LqEspIrq *,unsigned model);
void lq_esp_irq_reset(LqEspIrq *);
/* Firmware-slot boundary only; not an assertion that CPU reset resets the
 * hardware matrix. Clears this bank's routes, preserving shared sources. */
bool lq_esp_irq_reset_routes(LqEspIrq *,unsigned cpu);
/* Peripheral source input, at an accepted owner boundary. core_mask=1/2/3
 * allows target-specific sources (e.g. future GPIO producers). Software
 * sources belong exclusively to their MMIO registers, never this setter. */
bool lq_esp_irq_source(LqEspIrq *,unsigned core_mask,unsigned source,bool level);
uint32_t lq_esp_irq_outputs(const LqEspIrq *,unsigned cpu);
/* Matrix values are CPU interrupt NUMBERS; checked Xtensa set_irq uses the
 * external-input INDEX. Internal interrupt numbers return -1. */
int lq_esp_irq_external_index(unsigned cpu_interrupt);
/* Absolute, aligned 32-bit register addresses only. Reserved high bits are
 * masked; writes to raw status are ignored. Unknown offsets are refused
 * without mutation/output changes. No other DPORT/SYSTEM registers implied. */
bool lq_esp_irq_read(const LqEspIrq *,uint32_t address,uint32_t *);
bool lq_esp_irq_write(LqEspIrq *,uint32_t address,uint32_t value);
#ifdef __cplusplus
}
#endif
#endif
