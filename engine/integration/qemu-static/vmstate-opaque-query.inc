/* Count live serializer registrations whose state belongs to an exact owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
unsigned lqemu_vmstate_opaque_entries(const void *opaque)
{
    SaveStateEntry *entry;
    unsigned count = 0;
    QTAILQ_FOREACH(entry, &savevm_state.handlers, entry) {
        count += entry->opaque == opaque;
    }
    return count;
}
