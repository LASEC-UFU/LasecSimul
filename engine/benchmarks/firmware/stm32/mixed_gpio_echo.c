/* GPIO leg of the real FPGA -> PLC -> MCU -> FPGA timing fixture.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "selftest.h"

int main(void)
{
    clock_168mhz();tick_init();
    RCC_AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    pin_mode(PORT_B,0,MODE_IN);
    pin_mode(PORT_B,1,MODE_OUT);
    for (;;) {
        GPIO_BSRR(PORT_B) = (GPIO_IDR(PORT_B)&1) ? (1u<<1) : (1u<<17);
        __asm volatile("wfi");
    }
}
