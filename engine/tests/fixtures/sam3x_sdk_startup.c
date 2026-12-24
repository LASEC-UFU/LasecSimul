/* Original application using unmodified upstream SAM/CMSIS startup, device
 * headers, SystemInit/SystemCoreClockUpdate and linker script. No Arduino
 * main/init/USB/serial implementation is substituted or claimed here.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "sam3xa.h"
#include "sam3x_sdk_state.h"
volatile Sam3xSdkState sam_state;
volatile uint32_t sam_initialized=SAM3X_SDK_INITIALIZED;
volatile uint32_t sam_zero;
static const uint32_t led=UINT32_C(1)<<27,input=UINT32_C(1)<<26;
static void indicate(void){
    PIOB->PIO_PER=led;
    PIOB->PIO_PUDR=led;
    PIOB->PIO_OER=led;
    PIOB->PIO_SODR=led;
}
void Fault_Handler(void){
    sam_state.magic=SAM3X_SDK_MAGIC;sam_state.error=0xf00;
    indicate();for(;;)__WFI();
}
/* Generated aliases provide the ordinary fault policy for unused vector
 * entries. The upstream vector table and Reset_Handler remain unmodified. */
#include "sam3x_test_handlers.h"
void PIOB_Handler(void){
    sam_state.pio_status=PIOB->PIO_ISR;
    sam_state.pads=PIOB->PIO_PDSR;
    sam_state.pio_ipsr=__get_IPSR();
    ++sam_state.pio_irqs;
}
void SysTick_Handler(void){sam_state.tick_ipsr=__get_IPSR();++sam_state.ticks;}
int main(void){
    WDT->WDT_MR=WDT_MR_WDDIS;
    sam_state.magic=SAM3X_SDK_MAGIC;
    sam_state.initialized=sam_initialized;
    sam_state.zero=sam_zero;
    sam_state.initial_clock=SystemCoreClock;
    if(sam_initialized!=SAM3X_SDK_INITIALIZED || sam_zero || SystemCoreClock!=4000000){
        sam_state.error=1;indicate();for(;;)__WFI();
    }
    SystemInit();
    sam_state.system_clock=SystemCoreClock;
    SystemCoreClock=0;
    SystemCoreClockUpdate();
    sam_state.computed_clock=SystemCoreClock;
    sam_state.vtor=SCB->VTOR;
    if(SystemCoreClock!=84000000 || sam_state.system_clock!=84000000 || sam_state.vtor!=0x80000){
        sam_state.error=2;indicate();for(;;)__WFI();
    }
    system_init_flash(SystemCoreClock);
    PMC->PMC_PCER0=UINT32_C(1)<<ID_PIOB;
    PIOB->PIO_PER=led|input;
    PIOB->PIO_PUDR=led|input;
    PIOB->PIO_ODR=input;
    PIOB->PIO_OER=led;
    PIOB->PIO_AIMER=input;
    PIOB->PIO_ESR=input;
    PIOB->PIO_REHLSR=input;
    (void)PIOB->PIO_ISR;
    PIOB->PIO_IER=input;
    NVIC_EnableIRQ(PIOB_IRQn);
    if(SysTick_Config(SystemCoreClock/1000)){sam_state.error=3;indicate();for(;;)__WFI();}
    PIOB->PIO_SODR=led;
    while(!sam_state.pio_irqs || sam_state.ticks<3)__WFI();
    SysTick->CTRL=0;
    PIOB->PIO_CODR=led;
    for(;;)__WFI();
}
