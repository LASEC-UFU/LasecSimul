/* Own application with original SAM/CMSIS startup and SystemInit. Exercises
 * UPLL IRQ5 and UOTGHS software IRQ40; no host/endpoint transfer is claimed.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "sam3xa.h"
#include "sam3x_sdk_state.h"
volatile Sam3xSdkState sam_state;
volatile uint32_t sam_initialized=SAM3X_SDK_INITIALIZED,sam_zero;
volatile uint32_t sam_usb_metrics[8];
static const uint32_t led=UINT32_C(1)<<27,input=UINT32_C(1)<<26;
static void indicate(void){PIOB->PIO_PER=led;PIOB->PIO_PUDR=led;PIOB->PIO_OER=led;PIOB->PIO_SODR=led;}
void Fault_Handler(void){sam_state.magic=SAM3X_SDK_MAGIC;sam_state.error=0xf00;indicate();for(;;)__WFI();}
#include "sam3x_test_handlers.h"
void PMC_Handler(void){++sam_usb_metrics[0];sam_usb_metrics[2]=__get_IPSR();PMC->PMC_IDR=PMC_IDR_LOCKU;}
void UOTGHS_Handler(void){sam_usb_metrics[7]=UOTGHS->UOTGHS_DEVISR;++sam_usb_metrics[1];sam_usb_metrics[4]=__get_IPSR();UOTGHS->UOTGHS_DEVICR=UOTGHS_DEVICR_EORSTC;}
void PIOB_Handler(void){sam_state.pio_status=PIOB->PIO_ISR;sam_state.pads=PIOB->PIO_PDSR;sam_state.pio_ipsr=__get_IPSR();++sam_state.pio_irqs;}
void SysTick_Handler(void){sam_state.tick_ipsr=__get_IPSR();++sam_state.ticks;}
int main(void){
    WDT->WDT_MR=WDT_MR_WDDIS;sam_state.magic=SAM3X_SDK_MAGIC;
    sam_state.initialized=sam_initialized;sam_state.zero=sam_zero;sam_state.initial_clock=SystemCoreClock;
    if(sam_initialized!=SAM3X_SDK_INITIALIZED || sam_zero || SystemCoreClock!=4000000){sam_state.error=1;indicate();for(;;)__WFI();}
    SystemInit();sam_state.system_clock=SystemCoreClock;SystemCoreClock=0;SystemCoreClockUpdate();
    sam_state.computed_clock=SystemCoreClock;sam_state.vtor=SCB->VTOR;
    if(SystemCoreClock!=84000000 || sam_state.system_clock!=84000000 || sam_state.vtor!=0x80000){sam_state.error=2;indicate();for(;;)__WFI();}
    system_init_flash(SystemCoreClock);
    PMC->PMC_PCER1=UINT32_C(1)<<(ID_UOTGHS-32);NVIC_EnableIRQ(PMC_IRQn);PMC->PMC_IER=PMC_IER_LOCKU;
    PMC->CKGR_UCKR=CKGR_UCKR_UPLLEN|CKGR_UCKR_UPLLCOUNT(3);
    while(!(PMC->PMC_SR&PMC_SR_LOCKU));while(!sam_usb_metrics[0])__WFI();
    PMC->PMC_USB=PMC_USB_USBS|PMC_USB_USBDIV(9);PMC->PMC_SCER=PMC_SCER_UOTGCLK;
    UOTGHS->UOTGHS_CTRL=UOTGHS_CTRL_UIMOD|UOTGHS_CTRL_OTGPADE|UOTGHS_CTRL_USBE;
    sam_usb_metrics[3]=PMC->PMC_PCSR1;sam_usb_metrics[5]=PMC->CKGR_UCKR;sam_usb_metrics[6]=UOTGHS->UOTGHS_SR;
    UOTGHS->UOTGHS_DEVCTRL=0;NVIC_EnableIRQ(UOTGHS_IRQn);
    UOTGHS->UOTGHS_DEVIER=UOTGHS_DEVIER_EORSTES;UOTGHS->UOTGHS_DEVIFR=UOTGHS_DEVIFR_EORSTS;
    while(!sam_usb_metrics[1])__WFI();
    if(sam_usb_metrics[0]!=1 || sam_usb_metrics[1]!=1 || sam_usb_metrics[2]!=21 || sam_usb_metrics[4]!=56 ||
       sam_usb_metrics[3]!=0x100 || !(sam_usb_metrics[5]&CKGR_UCKR_UPLLEN) ||
       sam_usb_metrics[6]!=0x4400 || !(sam_usb_metrics[7]&UOTGHS_DEVISR_EORST)){
        sam_state.error=0x40;indicate();for(;;)__WFI();
    }
    UOTGHS->UOTGHS_DEVIDR=UOTGHS_DEVIDR_EORSTEC;
    PMC->PMC_PCER0=UINT32_C(1)<<ID_PIOB;PIOB->PIO_PER=led|input;PIOB->PIO_PUDR=led|input;
    PIOB->PIO_ODR=input;PIOB->PIO_OER=led;PIOB->PIO_AIMER=input;PIOB->PIO_ESR=input;PIOB->PIO_REHLSR=input;
    (void)PIOB->PIO_ISR;PIOB->PIO_IER=input;NVIC_EnableIRQ(PIOB_IRQn);
    if(SysTick_Config(SystemCoreClock/1000)){sam_state.error=3;indicate();for(;;)__WFI();}
    PIOB->PIO_SODR=led;while(!sam_state.pio_irqs || sam_state.ticks<3)__WFI();
    SysTick->CTRL=0;PIOB->PIO_CODR=led;for(;;)__WFI();
}
