/* Ordering and matching of memory event registrations.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static int lqemu_event_compare(const MemoryRegionIoeventfd *left, const MemoryRegionIoeventfd *right)
{
    if (!int128_eq(left->addr.start, right->addr.start)) {
        return int128_lt(left->addr.start, right->addr.start) ? -1 : 1;
    }
    if (!int128_eq(left->addr.size, right->addr.size)) {
        return int128_lt(left->addr.size, right->addr.size) ? -1 : 1;
    }
    if (left->match_data != right->match_data) { return left->match_data ? 1 : -1; }
    if (left->match_data && left->data != right->data) { return left->data < right->data ? -1 : 1; }
    uintptr_t a = (uintptr_t)left->e, b = (uintptr_t)right->e;
    return a == b ? 0 : a < b ? -1 : 1;
}

static bool lqemu_event_matches(const MemoryRegionIoeventfd *left, const MemoryRegionIoeventfd *right)
{
    if (!int128_eq(left->addr.start, right->addr.start)) { return false; }
    /* A zero-size registration retains the legacy any-width match. */
    if (!int128_nz(left->addr.size) || !int128_nz(right->addr.size)) { return true; }
    return int128_eq(left->addr.size, right->addr.size) && left->e == right->e &&
        left->match_data == right->match_data && (!left->match_data || left->data == right->data);
}
