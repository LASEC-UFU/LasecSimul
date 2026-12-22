/* STM32F4 nominal clock tree, independently implemented from RM0090/RM0368.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ST_RCC_CLOCK_H
#define LQEMU_ST_RCC_CLOCK_H
#include "st_rcc.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqStRccRate {uint64_t num,den;} LqStRccRate;
typedef struct LqStRccRates {LqStRccRate sysclk,hclk,pclk1,pclk2,apb1_timer,apb2_timer,pll48;} LqStRccRates;
enum {LQ_ST_RCC_PROFILE_F4=0,LQ_ST_RCC_PROFILE_F411=1};
/* All-zero limits preserve the original F405 profile. Custom limits are
 * supplied as one complete descriptor-backed set, including zero fixed bits. */
typedef struct LqStRccClockConfig {
    uint32_t hsi_hz,hse_hz,hsi_start_ns,hse_start_ns,pll_lock_ns;
    uint32_t sysclk_max_hz,hclk_max_hz,pclk1_max_hz,pclk2_max_hz;
    uint32_t pll_n_min,gpio_mask,ahb1_fixed_bits;
    uint32_t profile; /* zero retains the original F405/F401 bus/VCO envelope */
} LqStRccClockConfig;
typedef struct LqStRccClock {
    LqStRcc gates;LqStRccClockConfig config;
    uint32_t cr,pllcfgr,cfgr,cir;
    uint32_t apb1_supported,apb1enr,apb1rstr,ahb1_supported;
    uint64_t now,hsi_due,hse_due,pll_due;
} LqStRccClock;
bool lq_st_rcc_clock_init(LqStRccClock *,LqStRccClockConfig);
/* Explicit descriptor-backed TIM2..5 APB1 gate/reset mask (bits 0..3).
 * The fixed profiles keep mask zero and refuse this register subset. */
bool lq_st_rcc_clock_init_apb1(LqStRccClock *,LqStRccClockConfig,uint32_t timer_mask);
/* Explicit owned async USART2/3 (bits 17/18) plus TIM2..5 mask. The older
 * timer-only initializer keeps rejecting non-timer gate selections. */
bool lq_st_rcc_clock_init_apb1_devices(LqStRccClock *,LqStRccClockConfig,uint32_t mask);
/* Explicit DMA1/2 AHB1 gate/reset bits 21/22. No unselected device is enabled
 * implicitly. The existing initializers keep their original refusal policy. */
bool lq_st_rcc_clock_init_devices(LqStRccClock *,LqStRccClockConfig,uint32_t apb1_mask,uint32_t ahb1_mask);
bool lq_st_rcc_clock_rates(const LqStRccClock *,LqStRccRates *);
bool lq_st_rcc_clock_read(const LqStRccClock *,uint32_t offset,uint32_t *);
/* Pure plan: no input mutation. Caller publishes candidate/effects only after
 * the CPU clock transaction succeeds. Incompatible/unsupported writes refuse.
 * No FLASH wait-state/VOS model, MCO, CSS, RTC, PLLI2S or low-power controller. */
bool lq_st_rcc_clock_write(const LqStRccClock *,uint32_t offset,uint32_t value,uint64_t now,LqStRccClock *candidate,LqStRccEffects *);
/* Readiness transitions only: SWS switches separately on an accounted CPU
 * boundary through switch(). Configured delays are nominal model parameters,
 * not an analog startup guarantee. No event is charged as a CPU instruction. */
bool lq_st_rcc_clock_advance(LqStRccClock *,uint64_t now);
uint64_t lq_st_rcc_clock_next(const LqStRccClock *);
bool lq_st_rcc_clock_pending(const LqStRccClock *);
bool lq_st_rcc_clock_switch(const LqStRccClock *,LqStRccClock *candidate);
bool lq_st_rcc_clock_irq(const LqStRccClock *);
#ifdef __cplusplus
}
#endif
#endif
