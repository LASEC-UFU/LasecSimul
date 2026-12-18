/* MMIO value composition, tracing and device reentrancy.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static int lqemu_memory_cpu_index(void) { return current_cpu ? current_cpu->cpu_index : -1; }
static void lqemu_memory_endian(MemoryRegion *region, uint64_t *value, MemOp operation)
{
    if ((operation & MO_BSWAP) == devend_memop(region->ops->endianness)) { return; }
    switch (operation & MO_SIZE) {
    case MO_8: return;
    case MO_16: *value = __builtin_bswap16(*value); return;
    case MO_32: *value = __builtin_bswap32(*value); return;
    case MO_64: *value = __builtin_bswap64(*value); return;
    default: g_assert_not_reached();
    }
}
static void lqemu_memory_trace(MemoryRegion *region, hwaddr address, uint64_t value, unsigned size, bool writing)
{
    if (region->subpage) {
        int cpu = lqemu_memory_cpu_index();
        if (writing) { trace_memory_region_subpage_write(cpu, region, address, value, size); }
        else { trace_memory_region_subpage_read(cpu, region, address, value, size); }
        return;
    }
    if (writing) {
        if (!trace_event_get_state_backends(TRACE_MEMORY_REGION_OPS_WRITE)) { return; }
    } else {
        if (!trace_event_get_state_backends(TRACE_MEMORY_REGION_OPS_READ)) { return; }
    }
    int cpu = lqemu_memory_cpu_index();
    hwaddr absolute = address;
    for (MemoryRegion *node = region; node; node = node->container) { absolute += node->addr; }
    if (writing) { trace_memory_region_ops_write(cpu, region, absolute, value, size, memory_region_name(region)); }
    else { trace_memory_region_ops_read(cpu, region, absolute, value, size, memory_region_name(region)); }
}

static __thread MemReentrancyGuard *lqemu_memory_guards;
void memory_region_accesses_abandoned(void)
{
    while (lqemu_memory_guards) {
        MemReentrancyGuard *guard = lqemu_memory_guards;
        lqemu_memory_guards = guard->outer;
        guard->engaged_in_io = false;
    }
}

static MemTxResult lqemu_memory_chunks(MemoryRegion *region, hwaddr address,
                                       uint64_t *value, unsigned size, MemTxAttrs attrs, bool writing)
{
    unsigned minimum = region->ops->impl.min_access_size ?: 1;
    unsigned maximum = region->ops->impl.max_access_size ?: 4;
    unsigned width = MAX(minimum, MIN(maximum, size));
    bool with_attrs = writing ? !region->ops->write : !region->ops->read;
    MemReentrancyGuard *guard = NULL;
    if (region->dev && !region->disable_reentrancy_guard && !region->ram_device &&
        !region->ram && !region->rom_device && !region->readonly) {
        guard = &region->dev->mem_reentrancy_guard;
        if (guard->engaged_in_io) {
            warn_report_once("Blocked re-entrant IO on MemoryRegion: %s at addr: 0x%" HWADDR_PRIX,
                memory_region_name(region), address);
            return MEMTX_ACCESS_ERROR;
        }
        guard->outer = lqemu_memory_guards;
        guard->engaged_in_io = true;
        lqemu_memory_guards = guard;
    }
    uint64_t mask = width == 8 ? UINT64_MAX : (UINT64_C(1) << (width * 8)) - 1;
    bool big = TARGET_BIG_ENDIAN ? region->ops->endianness != DEVICE_LITTLE_ENDIAN :
                                   region->ops->endianness == DEVICE_BIG_ENDIAN;
    MemTxResult result = MEMTX_OK;
    for (unsigned offset = 0; offset < size; offset += width) {
        int shift = big ? ((int)size - (int)width - (int)offset) * 8 : (int)offset * 8;
        uint64_t part = 0;
        if (writing) {
            part = (shift < 0 ? *value << -shift : *value >> shift) & mask;
            lqemu_memory_trace(region, address + offset, part, width, true);
            if (with_attrs) { result |= region->ops->write_with_attrs(region->opaque, address + offset, part, width, attrs); }
            else { region->ops->write(region->opaque, address + offset, part, width); }
        } else {
            if (with_attrs) { result |= region->ops->read_with_attrs(region->opaque, address + offset, &part, width, attrs); }
            else { part = region->ops->read(region->opaque, address + offset, width); }
            lqemu_memory_trace(region, address + offset, part, width, false);
            *value |= shift < 0 ? (part & mask) >> -shift : (part & mask) << shift;
        }
    }
    if (guard) {
        guard->engaged_in_io = false;
        lqemu_memory_guards = guard->outer;
    }
    return result;
}
