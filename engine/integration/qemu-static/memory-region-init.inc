/* Region construction and QOM metadata properties.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static void lqemu_region_dispose_none(MemoryRegion *region) { }
static void lqemu_region_dispose_ram(MemoryRegion *region) { qemu_ram_free(region->ram_block); }

static char *lqemu_region_property_name(const char *name)
{
    GString *result = g_string_new(NULL);
    for (const unsigned char *byte = (const unsigned char *)name; *byte; byte++) {
        if (*byte == '/' || *byte == '\\' || *byte == '[' || *byte == ']') {
            g_string_append_printf(result, "\\x%02x", (unsigned)*byte);
        } else {
            g_string_append_c(result, *byte);
        }
    }
    g_string_append(result, "[*]");
    return g_string_free(result, false);
}

static void lqemu_region_initialize(MemoryRegion *region, Object *owner, const char *name, uint64_t size)
{
    region->size = size == UINT64_MAX ? int128_2_64() : int128_make64(size);
    region->name = g_strdup(name);
    region->owner = owner;
    region->dev = (DeviceState *)object_dynamic_cast(owner, TYPE_DEVICE);
    region->ram_block = NULL;
    if (name) {
        char *property = lqemu_region_property_name(name);
        Object *parent = owner ? owner : container_get(qdev_get_machine(), "/unattached");
        object_property_add_child(parent, property, OBJECT(region));
        object_unref(OBJECT(region));
        g_free(property);
    }
}

void memory_region_init(MemoryRegion *region, Object *owner, const char *name, uint64_t size)
{
    object_initialize(region, sizeof(*region), TYPE_MEMORY_REGION);
    lqemu_region_initialize(region, owner, name, size);
}

static void lqemu_region_container_get(Object *object, Visitor *visitor, const char *name,
                                       void *opaque, Error **error)
{
    MemoryRegion *region = MEMORY_REGION(object);
    char *path = region->container ? object_get_canonical_path(OBJECT(region->container)) : g_strdup("");
    visit_type_str(visitor, name, &path, error);
    g_free(path);
}
static Object *lqemu_region_container_resolve(Object *object, void *opaque, const char *part)
{ return OBJECT(MEMORY_REGION(object)->container); }
static void lqemu_region_priority_get(Object *object, Visitor *visitor, const char *name,
                                      void *opaque, Error **error)
{
    int32_t value = MEMORY_REGION(object)->priority;
    visit_type_int32(visitor, name, &value, error);
}
static void lqemu_region_size_get(Object *object, Visitor *visitor, const char *name,
                                  void *opaque, Error **error)
{
    uint64_t value = memory_region_size(MEMORY_REGION(object));
    visit_type_uint64(visitor, name, &value, error);
}

static void lqemu_region_bootstrap(Object *object)
{
    MemoryRegion *region = MEMORY_REGION(object);
    region->ops = &unassigned_mem_ops;
    region->enabled = true;
    region->romd_mode = true;
    region->destructor = lqemu_region_dispose_none;
    QTAILQ_INIT(&region->subregions);
    QTAILQ_INIT(&region->coalesced);
    ObjectProperty *container = object_property_add(object, "container", "link<" TYPE_MEMORY_REGION ">",
        lqemu_region_container_get, NULL, NULL, NULL);
    container->resolve = lqemu_region_container_resolve;
    object_property_add_uint64_ptr(object, "addr", &region->addr, OBJ_PROP_FLAG_READ);
    object_property_add(object, "priority", "uint32", lqemu_region_priority_get, NULL, NULL, NULL);
    object_property_add(object, "size", "uint64", lqemu_region_size_get, NULL, NULL, NULL);
}
