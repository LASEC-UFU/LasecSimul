/* Memory interface records and callback contracts for the MCU profile.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Field order preserves the measured integration ABI, including Lasec timing.
 */
#ifndef LQEMU_MEMORY_TYPES_H
#define LQEMU_MEMORY_TYPES_H

#define TYPE_MEMORY_REGION "memory-region"
DECLARE_INSTANCE_CHECKER(MemoryRegion, MEMORY_REGION, TYPE_MEMORY_REGION)
#define TYPE_IOMMU_MEMORY_REGION "iommu-memory-region"
typedef struct IOMMUMemoryRegionClass IOMMUMemoryRegionClass;
DECLARE_OBJ_CHECKERS(IOMMUMemoryRegion, IOMMUMemoryRegionClass, IOMMU_MEMORY_REGION, TYPE_IOMMU_MEMORY_REGION)
#define TYPE_RAM_DISCARD_MANAGER "ram-discard-manager"
typedef struct RamDiscardManager RamDiscardManager;
typedef struct RamDiscardManagerClass RamDiscardManagerClass;
DECLARE_OBJ_CHECKERS(RamDiscardManager, RamDiscardManagerClass, RAM_DISCARD_MANAGER, TYPE_RAM_DISCARD_MANAGER)

#define RAM_ADDR_INVALID (~(ram_addr_t)0)
#define MAX_PHYS_ADDR_SPACE_BITS 62
#define MAX_PHYS_ADDR ((((hwaddr)1) << MAX_PHYS_ADDR_SPACE_BITS) - 1)
#define GLOBAL_DIRTY_MIGRATION (1U << 0)
#define GLOBAL_DIRTY_DIRTY_RATE (1U << 1)
#define GLOBAL_DIRTY_LIMIT (1U << 2)
#define GLOBAL_DIRTY_MASK 7
extern unsigned int global_dirty_tracking;

/* RAM allocation policy bits are consumed by the physical backing backend. */
#define RAM_PREALLOC (1 << 0)
#define RAM_SHARED (1 << 1)
#define RAM_RESIZEABLE (1 << 2)
#define RAM_UF_ZEROPAGE (1 << 3)
#define RAM_MIGRATABLE (1 << 4)
#define RAM_PMEM (1 << 5)
#define RAM_UF_WRITEPROTECT (1 << 6)
#define RAM_NORESERVE (1 << 7)
#define RAM_PROTECTED (1 << 8)
#define RAM_NAMED_FILE (1 << 9)
#define RAM_READONLY (1 << 10)
#define RAM_READONLY_FD (1 << 11)
#define RAM_GUEST_MEMFD (1 << 12)

typedef struct MemoryRegionOps MemoryRegionOps;
typedef struct FlatRange FlatRange;
typedef struct AddressSpaceDispatch AddressSpaceDispatch;
typedef struct CoalescedMemoryRange CoalescedMemoryRange;
typedef struct MemoryRegionIoeventfd MemoryRegionIoeventfd;
struct ReservedRegion { Range range; unsigned type; };

/* Sections borrow their region/view unless acquired through the copy API. */
struct MemoryRegionSection {
    Int128 size;
    MemoryRegion *mr;
    FlatView *fv;
    hwaddr offset_within_region, offset_within_address_space;
    bool readonly, nonvolatile, unmergeable;
};

typedef enum { IOMMU_NONE=0, IOMMU_RO=1, IOMMU_WO=2, IOMMU_RW=3 } IOMMUAccessFlags;
#define IOMMU_ACCESS_FLAG(read, write) (((read) ? IOMMU_RO : 0) | ((write) ? IOMMU_WO : 0))
typedef struct IOMMUTLBEntry {
    AddressSpace *target_as;
    hwaddr iova, translated_addr, addr_mask;
    IOMMUAccessFlags perm;
} IOMMUTLBEntry;
typedef enum {
    IOMMU_NOTIFIER_NONE=0, IOMMU_NOTIFIER_UNMAP=1,
    IOMMU_NOTIFIER_MAP=2, IOMMU_NOTIFIER_DEVIOTLB_UNMAP=4,
} IOMMUNotifierFlag;
#define IOMMU_NOTIFIER_IOTLB_EVENTS (IOMMU_NOTIFIER_MAP | IOMMU_NOTIFIER_UNMAP)
#define IOMMU_NOTIFIER_DEVIOTLB_EVENTS IOMMU_NOTIFIER_DEVIOTLB_UNMAP
#define IOMMU_NOTIFIER_ALL (IOMMU_NOTIFIER_IOTLB_EVENTS | IOMMU_NOTIFIER_DEVIOTLB_EVENTS)
typedef struct IOMMUNotifier IOMMUNotifier;
typedef void (*IOMMUNotify)(IOMMUNotifier *observer, IOMMUTLBEntry *entry);
struct IOMMUNotifier {
    IOMMUNotify notify;
    IOMMUNotifierFlag notifier_flags;
    hwaddr start, end;
    int iommu_idx;
    QLIST_ENTRY(IOMMUNotifier) node;
};
typedef struct IOMMUTLBEvent { IOMMUNotifierFlag type; IOMMUTLBEntry entry; } IOMMUTLBEvent;

struct MemoryRegionOps {
    uint64_t (*read)(void *context, hwaddr offset, unsigned width);
    void (*write)(void *context, hwaddr offset, uint64_t value, unsigned width);
    MemTxResult (*read_with_attrs)(void *context, hwaddr offset, uint64_t *value, unsigned width, MemTxAttrs attrs);
    MemTxResult (*write_with_attrs)(void *context, hwaddr offset, uint64_t value, unsigned width, MemTxAttrs attrs);
    enum device_endian endianness;
    struct {
        unsigned min_access_size, max_access_size;
        bool unaligned;
        bool (*accepts)(void *context, hwaddr offset, unsigned width, bool write, MemTxAttrs attrs);
    } valid;
    struct { unsigned min_access_size, max_access_size; bool unaligned; } impl;
};

typedef struct MemoryRegionClass { ObjectClass parent_class; } MemoryRegionClass;
enum IOMMUMemoryRegionAttr { IOMMU_ATTR_SPAPR_TCE_FD };
struct IOMMUMemoryRegionClass {
    MemoryRegionClass parent_class;
    IOMMUTLBEntry (*translate)(IOMMUMemoryRegion *region, hwaddr offset, IOMMUAccessFlags access, int index);
    uint64_t (*get_min_page_size)(IOMMUMemoryRegion *region);
    int (*notify_flag_changed)(IOMMUMemoryRegion *region, IOMMUNotifierFlag before, IOMMUNotifierFlag after, Error **error);
    void (*replay)(IOMMUMemoryRegion *region, IOMMUNotifier *observer);
    int (*get_attr)(IOMMUMemoryRegion *region, enum IOMMUMemoryRegionAttr attribute, void *value);
    int (*attrs_to_index)(IOMMUMemoryRegion *region, MemTxAttrs attrs);
    int (*num_indexes)(IOMMUMemoryRegion *region);
};

typedef struct RamDiscardListener RamDiscardListener;
typedef int (*NotifyRamPopulate)(RamDiscardListener *observer, MemoryRegionSection *range);
typedef void (*NotifyRamDiscard)(RamDiscardListener *observer, MemoryRegionSection *range);
typedef int (*ReplayRamPopulate)(MemoryRegionSection *range, void *context);
typedef void (*ReplayRamDiscard)(MemoryRegionSection *range, void *context);
struct RamDiscardListener {
    NotifyRamPopulate notify_populate;
    NotifyRamDiscard notify_discard;
    bool double_discard_supported;
    MemoryRegionSection *section;
    QLIST_ENTRY(RamDiscardListener) next;
};
struct RamDiscardManagerClass {
    InterfaceClass parent_class;
    uint64_t (*get_min_granularity)(const RamDiscardManager *manager, const MemoryRegion *region);
    bool (*is_populated)(const RamDiscardManager *manager, const MemoryRegionSection *range);
    int (*replay_populated)(const RamDiscardManager *manager, MemoryRegionSection *range, ReplayRamPopulate callback, void *context);
    void (*replay_discarded)(const RamDiscardManager *manager, MemoryRegionSection *range, ReplayRamDiscard callback, void *context);
    void (*register_listener)(RamDiscardManager *manager, RamDiscardListener *observer, MemoryRegionSection *range);
    void (*unregister_listener)(RamDiscardManager *manager, RamDiscardListener *observer);
};

struct MemoryRegion {
    Object parent_obj;
    bool romd_mode, ram, subpage, readonly, nonvolatile, rom_device;
    bool flush_coalesced_mmio, unmergeable;
    uint8_t dirty_log_mask;
    bool is_iommu;
    RAMBlock *ram_block;
    Object *owner;
    DeviceState *dev;
    const MemoryRegionOps *ops;
    void *opaque;
    MemoryRegion *container;
    int mapped_via_alias;
    Int128 size;
    hwaddr addr;
    void (*destructor)(MemoryRegion *region);
    uint64_t align;
    bool terminates, ram_device, enabled, warning_printed;
    uint8_t vga_logging_count;
    MemoryRegion *alias;
    hwaddr alias_offset;
    int32_t priority;
    QTAILQ_HEAD(, MemoryRegion) subregions;
    QTAILQ_ENTRY(MemoryRegion) subregions_link;
    QTAILQ_HEAD(, CoalescedMemoryRange) coalesced;
    const char *name;
    unsigned ioeventfd_nb;
    MemoryRegionIoeventfd *ioeventfds;
    RamDiscardManager *rdm;
    bool disable_reentrancy_guard, lockless_io, plain_io32;
    uint8_t plain_io_sizes;
    bool (*undoable_access)(void *context, hwaddr offset, bool write, uint64_t *changed[2]);
};

/* Read hints refer to QEMU virtual time. Epoch updates remain serialized by
 * the existing device/scheduler contract; they do not sample host time.
 */
#define MEMORY_READ_UNTIL_TIMER INT64_MAX
extern int64_t memory_region_read_holds_until;
extern bool memory_region_read_repeats;
extern uint64_t memory_region_device_epoch;
struct IOMMUMemoryRegion {
    MemoryRegion parent_obj;
    QLIST_HEAD(, IOMMUNotifier) iommu_notify;
    IOMMUNotifierFlag iommu_notify_flags;
};
#define IOMMU_NOTIFIER_FOREACH(observer, region) QLIST_FOREACH(observer, &(region)->iommu_notify, node)

#define MEMORY_LISTENER_PRIORITY_MIN 0
#define MEMORY_LISTENER_PRIORITY_ACCEL 10
#define MEMORY_LISTENER_PRIORITY_DEV_BACKEND 10
struct MemoryListener {
    void (*begin)(MemoryListener *observer);
    void (*commit)(MemoryListener *observer);
    void (*region_add)(MemoryListener *observer, MemoryRegionSection *range);
    void (*region_del)(MemoryListener *observer, MemoryRegionSection *range);
    void (*region_nop)(MemoryListener *observer, MemoryRegionSection *range);
    void (*log_start)(MemoryListener *observer, MemoryRegionSection *range, int before, int after);
    void (*log_stop)(MemoryListener *observer, MemoryRegionSection *range, int before, int after);
    void (*log_sync)(MemoryListener *observer, MemoryRegionSection *range);
    void (*log_sync_global)(MemoryListener *observer, bool final);
    void (*log_clear)(MemoryListener *observer, MemoryRegionSection *range);
    bool (*log_global_start)(MemoryListener *observer, Error **error);
    void (*log_global_stop)(MemoryListener *observer);
    void (*log_global_after_sync)(MemoryListener *observer);
    void (*eventfd_add)(MemoryListener *observer, MemoryRegionSection *range, bool match, uint64_t value, EventNotifier *event);
    void (*eventfd_del)(MemoryListener *observer, MemoryRegionSection *range, bool match, uint64_t value, EventNotifier *event);
    void (*coalesced_io_add)(MemoryListener *observer, MemoryRegionSection *range, hwaddr offset, hwaddr length);
    void (*coalesced_io_del)(MemoryListener *observer, MemoryRegionSection *range, hwaddr offset, hwaddr length);
    unsigned priority;
    const char *name;
    AddressSpace *address_space;
    QTAILQ_ENTRY(MemoryListener) link;
    QTAILQ_ENTRY(MemoryListener) link_as;
};
typedef struct AddressSpaceMapClient { QEMUBH *bh; QLIST_ENTRY(AddressSpaceMapClient) link; } AddressSpaceMapClient;
#define DEFAULT_MAX_BOUNCE_BUFFER_SIZE 4096
struct AddressSpace {
    struct rcu_head rcu;
    char *name;
    MemoryRegion *root;
    FlatView *current_map;
    int ioeventfd_nb, ioeventfd_notifiers;
    MemoryRegionIoeventfd *ioeventfds;
    QTAILQ_HEAD(, MemoryListener) listeners;
    QTAILQ_ENTRY(AddressSpace) address_spaces_link;
    size_t max_bounce_buffer_size, bounce_buffer_size;
    QemuMutex map_client_list_lock;
    QLIST_HEAD(, AddressSpaceMapClient) map_client_list;
};
struct FlatView {
    struct rcu_head rcu;
    unsigned ref;
    FlatRange *ranges;
    unsigned nr, nr_allocated;
    AddressSpaceDispatch *dispatch;
    MemoryRegion *root;
};
struct MemoryRegionCache {
    uint8_t *ptr;
    hwaddr xlat, len;
    FlatView *fv;
    MemoryRegionSection mrs;
    bool is_write;
};
typedef bool (*flatview_cb)(Int128 start, Int128 length, const MemoryRegion *region, hwaddr offset, void *context);
#endif
