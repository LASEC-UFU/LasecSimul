/* IOMMU region lifecycle, notifier policy and replay for the MCU profile.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Device translation callbacks and physical translation remain external.
 */
static void lqemu_iommu_bootstrap(Object *object)
{
    MEMORY_REGION(object)->is_iommu = true;
}

void memory_region_init_iommu(void *storage, size_t bytes, const char *type,
                              Object *owner, const char *name, uint64_t length)
{
    object_initialize(storage, bytes, type);
    MemoryRegion *region = MEMORY_REGION(storage);
    IOMMUMemoryRegion *iommu = IOMMU_MEMORY_REGION(region);
    lqemu_region_initialize(region, owner, name, length);
    region->terminates = true;
    QLIST_INIT(&iommu->iommu_notify);
    iommu->iommu_notify_flags = IOMMU_NOTIFIER_NONE;
}

static IOMMUMemoryRegion *lqemu_iommu_target(MemoryRegion *region)
{
    while (region->alias) {
        region = region->alias;
    }
    return IOMMU_MEMORY_REGION(region);
}

static int lqemu_iommu_refresh(IOMMUMemoryRegion *iommu, Error **errp)
{
    IOMMUNotifierFlag combined = IOMMU_NOTIFIER_NONE;
    IOMMUNotifier *observer;
    IOMMU_NOTIFIER_FOREACH(observer, iommu) {
        combined |= observer->notifier_flags;
    }
    IOMMUMemoryRegionClass *methods = IOMMU_MEMORY_REGION_GET_CLASS(iommu);
    if (combined != iommu->iommu_notify_flags && methods->notify_flag_changed) {
        int result = methods->notify_flag_changed(iommu, iommu->iommu_notify_flags,
                                                  combined, errp);
        if (result) {
            return result;
        }
    }
    iommu->iommu_notify_flags = combined;
    return 0;
}

int memory_region_register_iommu_notifier(MemoryRegion *region,
                                          IOMMUNotifier *observer, Error **errp)
{
    IOMMUMemoryRegion *iommu = lqemu_iommu_target(region);
    assert(observer->notifier_flags != IOMMU_NOTIFIER_NONE);
    assert(observer->start <= observer->end);
    assert(observer->iommu_idx >= 0 &&
           observer->iommu_idx < memory_region_iommu_num_indexes(iommu));
    QLIST_INSERT_HEAD(&iommu->iommu_notify, observer, node);
    int result = lqemu_iommu_refresh(iommu, errp);
    if (result != 0) {
        QLIST_REMOVE(observer, node);
    }
    return result;
}

void memory_region_unregister_iommu_notifier(MemoryRegion *region,
                                             IOMMUNotifier *observer)
{
    IOMMUMemoryRegion *iommu = lqemu_iommu_target(region);
    QLIST_REMOVE(observer, node);
    lqemu_iommu_refresh(iommu, NULL);
}

uint64_t memory_region_iommu_get_min_page_size(IOMMUMemoryRegion *iommu)
{
    IOMMUMemoryRegionClass *methods = IOMMU_MEMORY_REGION_GET_CLASS(iommu);
    return methods->get_min_page_size ? methods->get_min_page_size(iommu)
                                      : TARGET_PAGE_SIZE;
}

void memory_region_iommu_replay(IOMMUMemoryRegion *iommu, IOMMUNotifier *observer)
{
    IOMMUMemoryRegionClass *methods = IOMMU_MEMORY_REGION_GET_CLASS(iommu);
    if (methods->replay) {
        methods->replay(iommu, observer);
    } else {
        uint64_t step = memory_region_iommu_get_min_page_size(iommu);
        hwaddr cursor = 0;
        while (cursor < memory_region_size(MEMORY_REGION(iommu))) {
            IOMMUTLBEntry entry = methods->translate(iommu, cursor, IOMMU_NONE,
                                                    observer->iommu_idx);
            if (entry.perm != IOMMU_NONE) {
                observer->notify(observer, &entry);
            }
            if (step > UINT64_MAX - cursor) {
                break;
            }
            cursor += step;
        }
    }
}

void memory_region_notify_iommu_one(IOMMUNotifier *observer,
                                    const IOMMUTLBEvent *event)
{
    IOMMUTLBEntry delivery = event->entry;
    hwaddr last = delivery.iova + delivery.addr_mask;
    if (event->type == IOMMU_NOTIFIER_UNMAP) {
        assert(delivery.perm == IOMMU_NONE);
    }
    if (last < observer->start || delivery.iova > observer->end) {
        return;
    }
    if (observer->notifier_flags & IOMMU_NOTIFIER_DEVIOTLB_UNMAP) {
        delivery.iova = MAX(delivery.iova, observer->start);
        delivery.addr_mask = MIN(last, observer->end) - delivery.iova;
    } else {
        assert(delivery.iova >= observer->start && last <= observer->end);
    }
    if (observer->notifier_flags & event->type) {
        observer->notify(observer, &delivery);
    }
}

void memory_region_notify_iommu(IOMMUMemoryRegion *iommu, int index,
                                const IOMMUTLBEvent event)
{
    assert(memory_region_is_iommu(MEMORY_REGION(iommu)));
    IOMMUNotifier *observer;
    IOMMU_NOTIFIER_FOREACH(observer, iommu) {
        if (observer->iommu_idx == index) {
            memory_region_notify_iommu_one(observer, &event);
        }
    }
}

void memory_region_unmap_iommu_notifier_range(IOMMUNotifier *observer)
{
    IOMMUTLBEvent event = {
        .type = IOMMU_NOTIFIER_UNMAP,
        .entry = { .target_as = &address_space_memory, .iova = observer->start,
            .addr_mask = observer->end - observer->start, .perm = IOMMU_NONE },
    };
    memory_region_notify_iommu_one(observer, &event);
}

int memory_region_iommu_get_attr(IOMMUMemoryRegion *iommu,
                                 enum IOMMUMemoryRegionAttr attribute, void *value)
{
    IOMMUMemoryRegionClass *methods = IOMMU_MEMORY_REGION_GET_CLASS(iommu);
    return methods->get_attr ? methods->get_attr(iommu, attribute, value) : -EINVAL;
}

int memory_region_iommu_attrs_to_index(IOMMUMemoryRegion *iommu, MemTxAttrs attrs)
{
    IOMMUMemoryRegionClass *methods = IOMMU_MEMORY_REGION_GET_CLASS(iommu);
    return methods->attrs_to_index ? methods->attrs_to_index(iommu, attrs) : 0;
}

int memory_region_iommu_num_indexes(IOMMUMemoryRegion *iommu)
{
    IOMMUMemoryRegionClass *methods = IOMMU_MEMORY_REGION_GET_CLASS(iommu);
    return methods->num_indexes ? methods->num_indexes(iommu) : 1;
}
