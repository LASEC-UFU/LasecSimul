/* Typed region constructors over the retained RAMBlock allocation API.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static uint8_t lqemu_io_plain_widths(const MemoryRegionOps *ops)
{
    if (!ops || !ops->read || !ops->write || ops->read_with_attrs || ops->write_with_attrs ||
        ops->valid.accepts || ops->endianness == DEVICE_BIG_ENDIAN ||
        (ops->endianness == DEVICE_NATIVE_ENDIAN && target_words_bigendian())) { return 0; }
    unsigned minimum = MAX(ops->valid.min_access_size ?: 1, ops->impl.min_access_size ?: 1);
    unsigned maximum = MIN(ops->valid.max_access_size ?: 4, ops->impl.max_access_size ?: 4);
    uint8_t widths = 0;
    for (unsigned width = 1; width <= 4; width *= 2) {
        if (width >= minimum && width <= maximum) { widths |= width; }
    }
    return widths;
}

void memory_region_init_io(MemoryRegion *region, Object *owner, const MemoryRegionOps *ops,
                            void *opaque, const char *name, uint64_t size)
{
    memory_region_init(region, owner, name, size);
    region->ops = ops ? ops : &unassigned_mem_ops;
    region->opaque = opaque;
    region->terminates = true;
    region->plain_io_sizes = lqemu_io_plain_widths(ops);
    region->plain_io32 = !!(region->plain_io_sizes & 4);
}

static void lqemu_region_backing_init(MemoryRegion *region, Object *owner, const char *name, uint64_t size)
{
    memory_region_init(region, owner, name, size);
    region->terminates = true;
    region->destructor = lqemu_region_dispose_ram;
}
static bool lqemu_region_backing_result(MemoryRegion *region, Error *failure, Error **error)
{
    if (!failure) { return true; }
    region->size = int128_zero();
    object_unparent(OBJECT(region));
    error_propagate(error, failure);
    return false;
}
bool memory_region_init_ram_flags_nomigrate(MemoryRegion *region, Object *owner, const char *name,
                                            uint64_t size, uint32_t flags, Error **error)
{
    Error *failure = NULL;
    lqemu_region_backing_init(region, owner, name, size);
    region->ram = true;
    region->ram_block = qemu_ram_alloc(size, flags, region, &failure);
    return lqemu_region_backing_result(region, failure, error);
}
bool memory_region_init_ram_nomigrate(MemoryRegion *region, Object *owner, const char *name,
                                      uint64_t size, Error **error)
{ return memory_region_init_ram_flags_nomigrate(region, owner, name, size, 0, error); }

bool memory_region_init_resizeable_ram(MemoryRegion *region, Object *owner, const char *name,
    uint64_t size, uint64_t maximum, void (*resized)(const char *, uint64_t, void *), Error **error)
{
    Error *failure = NULL;
    lqemu_region_backing_init(region, owner, name, size);
    region->ram = true;
    region->ram_block = qemu_ram_alloc_resizeable(size, maximum, resized, region, &failure);
    return lqemu_region_backing_result(region, failure, error);
}
#ifdef CONFIG_POSIX
bool memory_region_init_ram_from_file(MemoryRegion *region, Object *owner, const char *name,
    uint64_t size, uint64_t alignment, uint32_t flags, const char *path, ram_addr_t offset, Error **error)
{
    Error *failure = NULL;
    lqemu_region_backing_init(region, owner, name, size);
    region->ram = true;
    region->readonly = !!(flags & RAM_READONLY);
    region->align = alignment;
    region->ram_block = qemu_ram_alloc_from_file(size, region, flags, path, offset, &failure);
    return lqemu_region_backing_result(region, failure, error);
}
bool memory_region_init_ram_from_fd(MemoryRegion *region, Object *owner, const char *name,
    uint64_t size, uint32_t flags, int fd, ram_addr_t offset, Error **error)
{
    Error *failure = NULL;
    lqemu_region_backing_init(region, owner, name, size);
    region->ram = true;
    region->readonly = !!(flags & RAM_READONLY);
    region->ram_block = qemu_ram_alloc_from_fd(size, region, flags, fd, offset, &failure);
    return lqemu_region_backing_result(region, failure, error);
}
#endif
void memory_region_init_ram_ptr(MemoryRegion *region, Object *owner, const char *name, uint64_t size, void *pointer)
{
    assert(pointer);
    lqemu_region_backing_init(region, owner, name, size);
    region->ram = true;
    region->ram_block = qemu_ram_alloc_from_ptr(size, pointer, region, &error_abort);
}
void memory_region_init_ram_device_ptr(MemoryRegion *region, Object *owner, const char *name, uint64_t size, void *pointer)
{
    assert(pointer);
    lqemu_region_backing_init(region, owner, name, size);
    region->ram = true;
    region->ram_device = true;
    region->ops = &lqemu_ram_device_ops;
    region->opaque = region;
    region->ram_block = qemu_ram_alloc_from_ptr(size, pointer, region, &error_abort);
}
void memory_region_init_alias(MemoryRegion *region, Object *owner, const char *name,
                               MemoryRegion *target, hwaddr offset, uint64_t size)
{
    memory_region_init(region, owner, name, size);
    region->alias = target;
    region->alias_offset = offset;
}
bool memory_region_init_rom_nomigrate(MemoryRegion *region, Object *owner, const char *name, uint64_t size, Error **error)
{
    if (!memory_region_init_ram_nomigrate(region, owner, name, size, error)) { return false; }
    region->readonly = true;
    return true;
}
bool memory_region_init_rom_device_nomigrate(MemoryRegion *region, Object *owner, const MemoryRegionOps *ops,
    void *opaque, const char *name, uint64_t size, Error **error)
{
    assert(ops);
    Error *failure = NULL;
    lqemu_region_backing_init(region, owner, name, size);
    region->ops = ops;
    region->opaque = opaque;
    region->rom_device = true;
    region->ram_block = qemu_ram_alloc(size, 0, region, &failure);
    return lqemu_region_backing_result(region, failure, error);
}
