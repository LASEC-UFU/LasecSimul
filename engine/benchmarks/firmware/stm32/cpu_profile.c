/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Scalar FPU/DSP stay available; invalid NEON encodings preserve fault status. */
#include "selftest.h"

static volatile uint32_t faults, fault_errors;
static volatile uint32_t fault_status[3];

__attribute__((used, noinline)) static void fault_step(uint32_t *frame)
{
    volatile uint32_t *cfsr = (uint32_t *)0xe000ed28;
    const uint32_t expected[3] = { 1u << 16, 1u << 16, 1u << 19 };
    uint32_t status = *cfsr;
    if (faults < 3) {
        fault_status[faults] = status;
        if (status != expected[faults]) ++fault_errors;
    } else ++fault_errors;
    *cfsr = status;
    ++faults;
    frame[6] += 4;
}

__attribute__((naked)) void HardFault_Handler(void)
{
    __asm__ volatile("tst lr, #4\n"
                     "ite eq\n"
                     "mrseq r0, msp\n"
                     "mrsne r0, psp\n"
                     "b fault_step\n");
}

static uint32_t bits(float value)
{
    union { float f; uint32_t u; } result = { .f = value };
    return result.u;
}

int main(void)
{
    cycles_init(); clock_168mhz(); tick_init(); console_init();
    say("[BENCH] cpu-profile");
    volatile float a = 1.5f, b = 2.0f, c = 0.5f, four = 4.0f;
    uint32_t errors = 0, packed, saturated;
    float root;
    if (bits(a * b + c) != 0x40600000u) ++errors;
    if (bits((a + c) / b) != 0x3f800000u) ++errors;
    __asm__ volatile("vsqrt.f32 %0, %1" : "=t" (root) : "t" ((float)four));
    if (bits(root) != 0x40000000u) ++errors;
    __asm__ volatile("uadd8 %0, %1, %2" : "=r" (packed) : "r" (0xff017f80u), "r" (0x01020180u) : "cc");
    if (packed != 0x00038000u) ++errors;
    __asm__ volatile("ssat %0, #8, %1" : "=r" (saturated) : "r" (1000) : "cc");
    if (saturated != 127) ++errors;
    /* Thumb-2 vadd.i8 q0,q0,q0; vld1.8 {d0},[r0]; vcadd.f32 q0,q0,q0,#90. */
    __asm__ volatile(".inst.w 0xef000840\n.inst.w 0xf920070f\n.inst.w 0xfc900840\n" ::: "memory");
    for (;;) {
        say("[V] errors=%lu faults=%lu fault_errors=%lu fpu=3 dsp=2 status=%08lx,%08lx,%08lx",
            errors, faults, fault_errors, fault_status[0], fault_status[1], fault_status[2]);
        delay_ms(10);
    }
}
