/* F401 FLASH_ACR / PWR_CR clock-control subset at nominal 3.3V (RM0368).
 * No flash programming, PWR_CSR, analog regulator delays or cache timing.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ST_CLOCK_CONTROL_H
#define LQEMU_ST_CLOCK_CONTROL_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* scale1_hz=0 preserves the F401 subset and rejects VOS=3. */
typedef struct LqStClockControlConfig {uint32_t flash_step_hz,scale2_hz,scale3_hz,scale1_hz;} LqStClockControlConfig;
typedef struct LqStClockControl {
    LqStClockControlConfig config;uint32_t flash_acr,pwr_cr;
    uint64_t hclk_num,hclk_den;bool pwr_gate,pwr_reset,pll_on;
} LqStClockControl;
bool lq_st_clock_control_init(LqStClockControl *,LqStClockControlConfig);
/* Pure refusal: callers may plan on a copy before committing RCC/native Hz. */
bool lq_st_clock_control_clock(LqStClockControl *,uint64_t num,uint64_t den,bool gate,bool reset,bool pll_on);
bool lq_st_clock_control_read(const LqStClockControl *,bool power,uint32_t offset,uint32_t *value);
bool lq_st_clock_control_write(LqStClockControl *,bool power,uint32_t offset,uint32_t value);
#ifdef __cplusplus
}
#endif
#endif
