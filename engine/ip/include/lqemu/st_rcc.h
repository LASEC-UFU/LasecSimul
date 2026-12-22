/* STM32F405 RCC GPIO/SYSCFG gates and resets, RM0090 section 7.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ST_RCC_H
#define LQEMU_ST_RCC_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqStRcc {uint32_t cr,ahb1enr,apb2enr,ahb1rstr,apb2rstr;} LqStRcc;
typedef struct LqStRccEffects {uint16_t gpio_reset;bool syscfg_reset;} LqStRccEffects;
/* Fixed nominal HSI 16 MHz only until both CPU/native timer clocks can rebase.
 * Refusals preserve state and effects. Aligned word access, GPIO A-I/SYSCFG.
 * No PLL/HSE/divider change, CCM disable, other peripheral or low-power gates. */
bool lq_st_rcc_init(LqStRcc *,uint32_t reset_hz);
/* Fixed subset with explicit GPIO availability and mandatory AHB1 bits.
 * Configuration belongs to the caller; the original entry points retain F405. */
bool lq_st_rcc_init_devices(LqStRcc *,uint32_t reset_hz,uint32_t gpio_mask,uint32_t ahb1_fixed_bits);
bool lq_st_rcc_read(const LqStRcc *,uint32_t offset,uint32_t *value);
bool lq_st_rcc_write(LqStRcc *,uint32_t offset,uint32_t value,LqStRccEffects *);
bool lq_st_rcc_write_devices(LqStRcc *,uint32_t offset,uint32_t value,LqStRccEffects *,uint32_t gpio_mask,uint32_t ahb1_fixed_bits);
bool lq_st_rcc_gpio_access(const LqStRcc *,unsigned port);
bool lq_st_rcc_syscfg_access(const LqStRcc *);
#ifdef __cplusplus
}
#endif
#endif
