/* LQEMU MCU physical-memory runtime composition.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Public QEMU declarations and physical/QOM backends remain external inputs.
 */
#include "qemu/osdep.h"
#include "exec/address-spaces.h"
#include "exec/memory.h"
#include "exec/memory-internal.h"
#include "exec/ram_addr.h"
#include "hw/qdev-core.h"
#include "migration/vmstate.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "qemu/bitops.h"
#include "qemu/error-report.h"
#include "qemu/log.h"
#include "qemu/main-loop.h"
#include "qemu/module.h"
#include "qemu/rcu.h"
#include "qom/object.h"
#include "sysemu/kvm.h"
#include "sysemu/runstate.h"
#include "sysemu/tcg.h"
#include "trace.h"

/* Shared state is confined to this translation unit, except for the existing
 * dirty-log and read-timing interfaces used by retained runtime consumers.
 */
static bool memory_region_update_pending, ioeventfd_update_pending;
static QTAILQ_HEAD(LqemuMemoryObservers, MemoryListener) memory_listeners =
    QTAILQ_HEAD_INITIALIZER(memory_listeners);
static QTAILQ_HEAD(LqemuMemorySpaces, AddressSpace) address_spaces =
    QTAILQ_HEAD_INITIALIZER(address_spaces);
unsigned int global_dirty_tracking;
int64_t memory_region_read_holds_until;
bool memory_region_read_repeats;

#include "lqemu-memory-private.inc"
#include "lqemu-memory-notifications.inc"
#include "lqemu-memory-eventfd-key.inc"
#include "lqemu-memory-view.inc"
#include "lqemu-memory-access-engine.inc"
#include "lqemu-memory-topology.inc"
#include "lqemu-memory-eventfds.inc"
#include "lqemu-memory-coalesced.inc"
#include "lqemu-memory-updates.inc"
#include "lqemu-memory-publication.inc"
#include "lqemu-memory-region-init.inc"
#include "lqemu-memory-iommu.inc"
#include "lqemu-memory-access-policy.inc"
#include "lqemu-memory-dispatch.inc"
#include "lqemu-memory-region-builders.inc"
#include "lqemu-memory-region-state.inc"
#include "lqemu-memory-dirty.inc"
#include "lqemu-memory-discard.inc"
#include "lqemu-memory-iommu-translate.inc"
#include "lqemu-memory-ram.inc"
#include "lqemu-memory-graph.inc"
#include "lqemu-memory-lookup.inc"
#include "lqemu-memory-query.inc"
#include "lqemu-memory-dirty-global.inc"
#include "lqemu-memory-listeners.inc"
#include "lqemu-memory-address-space.inc"

#ifdef CONFIG_FUZZ
__attribute__((weak)) void fuzz_dma_read_cb(size_t address, size_t length,
                                           MemoryRegion *region)
{
    (void)address;
    (void)length;
    (void)region;
}
#endif

/* Base region, abstract translation region, then discard-manager interface.
 * Static storage outlives registration; subtype methods live in the units above.
 */
static const TypeInfo lqemu_memory_types[] = {
    {
        .name = TYPE_MEMORY_REGION,
        .parent = TYPE_OBJECT,
        .instance_size = sizeof(MemoryRegion),
        .class_size = sizeof(MemoryRegionClass),
        .instance_finalize = memory_region_finalize,
        .instance_init = lqemu_region_bootstrap,
    },
    {
        .name = TYPE_IOMMU_MEMORY_REGION,
        .parent = TYPE_MEMORY_REGION,
        .instance_size = sizeof(IOMMUMemoryRegion),
        .class_size = sizeof(IOMMUMemoryRegionClass),
        .instance_init = lqemu_iommu_bootstrap,
        .abstract = true,
    },
    {
        .name = TYPE_RAM_DISCARD_MANAGER,
        .parent = TYPE_INTERFACE,
        .class_size = sizeof(RamDiscardManagerClass),
    },
};

static void lqemu_memory_register(void)
{
    for (size_t index = 0; index < G_N_ELEMENTS(lqemu_memory_types); index++) {
        type_register_static(&lqemu_memory_types[index]);
    }
}
type_init(lqemu_memory_register)
