/* STM32F4 GPIO EXTI/SYSCFG interrupt path, RM0090 sections 9/12.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ST_EXTI_H
#define LQEMU_ST_EXTI_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqStExti {
    uint16_t ports[9],levels,imr,rtsr,ftsr,swier,pending;
    uint8_t route[16];
} LqStExti;
void lq_st_exti_init(LqStExti *);
void lq_st_exti_reset(LqStExti *);
/* SYSCFG peripheral reset changes only the mux; EXTI pending/config survive. */
void lq_st_exti_route_reset(LqStExti *);
/* Call only for accepted input levels, never tentative solver iterations. */
void lq_st_exti_sample(LqStExti *,unsigned port,uint16_t levels);
uint16_t lq_st_exti_irq(const LqStExti *);
/* Aligned 32-bit register accesses. GPIO lines 0..15 only. Event/WFE,
 * internal lines 16..22, MEMRMP and compensation are not implemented;
 * nonzero EMR/unsupported bits or offsets are refused without mutation. */
bool lq_st_exti_read(const LqStExti *,uint32_t offset,uint32_t *value);
bool lq_st_exti_write(LqStExti *,uint32_t offset,uint32_t value);
bool lq_st_exti_route_read(const LqStExti *,uint32_t offset,uint32_t *value);
bool lq_st_exti_route_write(LqStExti *,uint32_t offset,uint32_t value);
#ifdef __cplusplus
}
#endif
#endif
