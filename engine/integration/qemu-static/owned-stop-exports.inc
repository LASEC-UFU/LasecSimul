/* Appended to the whole inventory-bound DLL entry unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static bool owned_runner_requested(void)
{
    const char *v = getenv("LASECSIMUL_LQEMU_OWNED_RUNNER");
    return v && !strcmp(v, "1");
}
LQEMU_EXPORT unsigned lqemu_stop_protocol(void)
{
    /* Protocol 2 promises its first owner yield is already quiescent. The
     * owned request gate can yield earlier, so never make that promise to
     * an old host. It retains the older stop/retry path instead. */
    return owned_runner_requested() ? 0 : lqemu_inproc_negotiate_stop_protocol();
}
LQEMU_EXPORT unsigned lqemu_stop_protocol_ex(unsigned supported)
{
    if (supported < 3) return 0;
    return lqemu_inproc_negotiate_stop_protocol() == 2 ? 3 : 0;
}
LQEMU_EXPORT unsigned lqemu_vcpu_quiescent(void)
{
    return lqemu_inproc_vcpu_quiescent() ? 1 : 0;
}
