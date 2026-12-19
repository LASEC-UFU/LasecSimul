/* Remove reset callbacks which retain a pointer to the stopped M-profile CPU.
 * SPDX-License-Identifier: GPL-3.0-or-later */
unsigned lqemu_armv7m_cpu_reset_handlers(CPUState *cs, bool remove)
{
    ARMCPU *cpu = ARM_CPU(cs);
    if (!arm_feature(&cpu->env, ARM_FEATURE_M)) return 0;
    unsigned count = 0;
    while (lqemu_reset_handler_present(armv7m_reset, cpu)) {
        ++count;
        if (!remove) break;
        qemu_unregister_reset(armv7m_reset, cpu);
    }
    return count;
}
