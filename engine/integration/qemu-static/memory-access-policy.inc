/* Guest access acceptance and host-backed RAM-device callbacks.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static uint64_t lqemu_unassigned_read(void *opaque, hwaddr address, unsigned size) { return 0; }
static void lqemu_unassigned_write(void *opaque, hwaddr address, uint64_t value, unsigned size) { }
static bool lqemu_unassigned_accepts(void *opaque, hwaddr address, unsigned size, bool writing, MemTxAttrs attrs)
{ return false; }
const MemoryRegionOps unassigned_mem_ops = {
    .valid.accepts = lqemu_unassigned_accepts, .endianness = DEVICE_NATIVE_ENDIAN,
};

static uint64_t lqemu_ram_device_read(void *opaque, hwaddr address, unsigned size)
{
    MemoryRegion *region = opaque;
    const uint8_t *bytes = (const uint8_t *)region->ram_block->host + address;
    uint64_t value;
    switch (size) {
    case 1: value = bytes[0]; break;
    case 2: { uint16_t part; memcpy(&part, bytes, sizeof(part)); value = part; break; }
    case 4: { uint32_t part; memcpy(&part, bytes, sizeof(part)); value = part; break; }
    case 8: memcpy(&value, bytes, sizeof(value)); break;
    default: g_assert_not_reached();
    }
    trace_memory_region_ram_device_read(lqemu_memory_cpu_index(), region, address, value, size);
    return value;
}
static void lqemu_ram_device_write(void *opaque, hwaddr address, uint64_t value, unsigned size)
{
    MemoryRegion *region = opaque;
    uint8_t *bytes = (uint8_t *)region->ram_block->host + address;
    trace_memory_region_ram_device_write(lqemu_memory_cpu_index(), region, address, value, size);
    switch (size) {
    case 1: bytes[0] = value; break;
    case 2: { uint16_t part = value; memcpy(bytes, &part, sizeof(part)); break; }
    case 4: { uint32_t part = value; memcpy(bytes, &part, sizeof(part)); break; }
    case 8: memcpy(bytes, &value, sizeof(value)); break;
    default: g_assert_not_reached();
    }
}
static const MemoryRegionOps lqemu_ram_device_ops = {
    .read = lqemu_ram_device_read, .write = lqemu_ram_device_write, .endianness = DEVICE_HOST_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 8, .unaligned = true },
    .impl = { .min_access_size = 1, .max_access_size = 8, .unaligned = true },
};

bool memory_region_access_valid(MemoryRegion *region, hwaddr address, unsigned size, bool writing, MemTxAttrs attrs)
{
    const MemoryRegionOps *ops = region->ops;
    const char *reason = NULL;
    /* The device sees every request before alignment/width restrictions and
     * may switch its operation table while handling that request. */
    bool rejected = ops->valid.accepts && !ops->valid.accepts(region->opaque, address, size, writing, attrs);
    ops = region->ops;
    if (rejected) {
        reason = "rejected";
    } else if (!ops->valid.unaligned && (address & (size - 1))) {
        reason = "unaligned";
    } else if (ops->valid.max_access_size &&
               (size < ops->valid.min_access_size || size > ops->valid.max_access_size)) {
        reason = "invalid size";
    }
    if (!reason) { return true; }
    qemu_log_mask(LOG_GUEST_ERROR, "Invalid %s at addr 0x%" HWADDR_PRIX
        ", size %u, region '%s', reason: %s\n", writing ? "write" : "read",
        address, size, memory_region_name(region), reason);
    return false;
}
