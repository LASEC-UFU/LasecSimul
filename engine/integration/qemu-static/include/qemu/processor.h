/* Host spin-loop hint with a compiler barrier. Independent implementation.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_PROCESSOR_H
#define LQEMU_PROCESSOR_H
#if defined(_MSC_VER)
#include <intrin.h>
static __inline void cpu_relax(void) {
#if defined(_M_IX86) || defined(_M_X64)
    _mm_pause();
#elif defined(_M_ARM) || defined(_M_ARM64)
    __yield();
#endif
    _ReadWriteBarrier();
}
#else
static inline void cpu_relax(void) {
#if defined(__i386__) || defined(__x86_64__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__ __volatile__("yield");
#endif
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
}
#endif
#endif
