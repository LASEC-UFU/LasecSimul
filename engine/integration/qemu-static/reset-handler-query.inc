/* Observe the actual legacy-reset registry, without invoking handlers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
bool lqemu_reset_handler_present(void (*handler)(void *), void *opaque)
{
    return find_legacy_reset(handler, opaque) != NULL;
}
