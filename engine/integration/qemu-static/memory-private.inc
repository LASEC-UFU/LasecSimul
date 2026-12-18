/* Private physical-map representation for the LQEMU MCU profile.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * These records are opaque to other translation units; their layout is local.
 */
typedef struct LqemuMemorySpan {
    Int128 size;
    Int128 start;
} LqemuMemorySpan;

struct FlatRange {
    LqemuMemorySpan addr;
    hwaddr offset_in_region;
    MemoryRegion *mr;
    bool readonly, nonvolatile, romd_mode, unmergeable;
    uint8_t dirty_log_mask;
};

struct CoalescedMemoryRange {
    QTAILQ_ENTRY(CoalescedMemoryRange) link;
    LqemuMemorySpan addr;
};

struct MemoryRegionIoeventfd {
    EventNotifier *e;
    uint64_t data;
    LqemuMemorySpan addr;
    bool match_data;
};

static LqemuMemorySpan lqemu_span(Int128 start, Int128 size)
{
    return (LqemuMemorySpan) { .size = size, .start = start };
}

static Int128 lqemu_span_end(LqemuMemorySpan span)
{
    return int128_add(span.size, span.start);
}

/* A zero-width event is a point, included at the start but excluded at the
 * end of a nonempty span. Two empty spans never intersect. Keep signed origins
 * and 128-bit endpoints for alias projections and the complete address space.
 */
static bool lqemu_span_touches(LqemuMemorySpan left, LqemuMemorySpan right)
{
    if (int128_lt(left.start, right.start)) {
        return int128_lt(right.start, lqemu_span_end(left));
    }
    if (int128_lt(right.start, left.start)) {
        return int128_lt(left.start, lqemu_span_end(right));
    }
    return int128_gt(left.size, int128_zero()) ||
           int128_gt(right.size, int128_zero());
}

static MemoryRegionSection lqemu_section(const FlatRange *range, FlatView *view)
{
    MemoryRegionSection section = {0};
    section.fv = view;
    section.mr = range->mr;
    section.offset_within_address_space = int128_get64(range->addr.start);
    section.offset_within_region = range->offset_in_region;
    section.size = range->addr.size;
    section.readonly = range->readonly;
    section.nonvolatile = range->nonvolatile;
    section.unmergeable = range->unmergeable;
    return section;
}
