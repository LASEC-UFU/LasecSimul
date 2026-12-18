/* Physical topology contracts exercised in a complete MCU runtime.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "sysemu/sysemu.h"
#include "sysemu/runstate.h"
#include "exec/memory.h"
#include "qemu/rcu.h"
#include "qemu/thread.h"
#include "exec/memory-internal.h"
#include "exec/ramlist.h"
#include "exec/ram_addr.h"
#include "exec/address-spaces.h"
#include "qemu/event_notifier.h"
#include "qapi/error.h"
#include "qemu/memalign.h"
#include "hw/qdev-core.h"
#include <setjmp.h>

static unsigned checks, snapshots;
static uint64_t digest = UINT64_C(1469598103934665603);
#define CHECK(value) do { if (!(value)) { fprintf(stderr, "topology check failed: %s at %d\n", #value, __LINE__); abort(); } checks++; } while (0)
static void hash_word(uint64_t word)
{
    for (unsigned byte = 0; byte < 8; byte++) { digest = (digest ^ (word & 255)) * UINT64_C(1099511628211); word >>= 8; }
}
static uint64_t read_tag(void *opaque, hwaddr address, unsigned size)
{ return ((uintptr_t)opaque * UINT64_C(0x01010101)) ^ address; }
static void write_tag(void *opaque, hwaddr address, uint64_t value, unsigned size) { }
static const MemoryRegionOps io = {
    .read = read_tag, .write = write_tag, .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 8 },
    .impl = { .min_access_size = 1, .max_access_size = 8 },
};
static MemoryRegion root, a, b, c, low, container, alias1, alias2;
static AddressSpace space;
static bool a_on = true, b_on = true, container_on = true, alias_on = true;
static bool root_ro, a_ro, alias_ro, root_nv;
static hwaddr a_base, b_base = 0x100, alias_offset;
static uint64_t parallel_iterations;

typedef struct ViewInspection {
    Int128 end;
    uint64_t signature;
    unsigned ranges;
    bool valid;
} ViewInspection;
static bool inspect_held_range(Int128 begin, Int128 length, const MemoryRegion *mr,
                               hwaddr offset, void *opaque)
{
    ViewInspection *result = opaque;
    uintptr_t tag = mr ? (uintptr_t)mr->opaque : 0;
    uint64_t limit = tag == 1 ? 0x2000 : tag == 2 ? 0x400 : tag == 3 ? 0x1000 : tag == 4 ? 0x200 : 0;
    if (!limit || !int128_gt(length, int128_zero()) || int128_lt(begin, result->end) ||
        int128_gt(int128_add(begin, length), int128_make64(0x4000)) ||
        int128_gt(int128_add(int128_make64(offset), length), int128_make64(limit))) {
        result->valid = false;
        return true;
    }
    result->end = int128_add(begin, length);
    result->ranges++;
    uint64_t words[] = { int128_get64(begin), int128_get64(length), tag, offset };
    for (unsigned word = 0; word < G_N_ELEMENTS(words); word++) {
        for (unsigned byte = 0; byte < 8; byte++) {
            result->signature = (result->signature ^ (words[word] & 255)) * UINT64_C(1099511628211);
            words[word] >>= 8;
        }
    }
    return false;
}
static ViewInspection inspect_view(FlatView *view)
{
    ViewInspection result = { .end = int128_zero(), .signature = UINT64_C(1469598103934665603), .valid = true };
    flatview_for_each_range(view, inspect_held_range, &result);
    result.valid &= result.ranges == view->nr;
    return result;
}
typedef struct ViewReader { QemuThread thread; uint64_t iterations; bool valid; } ViewReader;
static QemuEvent reader_start;
static int readers_ready, readers_stop;
static void *read_views(void *opaque)
{
    ViewReader *reader = opaque;
    rcu_register_thread();
    qatomic_fetch_inc(&readers_ready);
    qemu_event_wait(&reader_start);
    reader->valid = true;
    do {
        FlatView *view = address_space_get_flatview(&space);
        rcu_read_lock();
        ViewInspection inspected = inspect_view(view);
        reader->valid &= inspected.valid;
        rcu_read_unlock();
        flatview_unref(view);
        reader->iterations++;
    } while (!qatomic_read(&readers_stop) || reader->iterations < 256);
    rcu_unregister_thread();
    return NULL;
}

static void ownership_stress(void)
{
    b_on = true; b_base = 0x100;
    memory_region_transaction_begin();
    memory_region_set_address(&b, b_base); memory_region_set_enabled(&b, true);
    memory_region_transaction_commit();
    FlatView *held = address_space_get_flatview(&space);
    ViewInspection original = inspect_view(held);
    CHECK(original.valid);
    b_on = false; memory_region_set_enabled(&b, false);
    FlatView *changed = address_space_get_flatview(&space);
    CHECK(changed != held);
    ViewInspection retained = inspect_view(held);
    CHECK(retained.valid && retained.signature == original.signature && retained.ranges == original.ranges);
    rcu_read_lock();
    hwaddr offset = 0, length = 4;
    CHECK(flatview_translate(held, 0x100, &offset, &length, false, MEMTXATTRS_UNSPECIFIED) == &b && offset == 0);
    length = 4;
    CHECK(flatview_translate(changed, 0x100, &offset, &length, false, MEMTXATTRS_UNSPECIFIED) != &b);
    rcu_read_unlock();
    flatview_unref(changed); flatview_unref(held);

    ViewReader readers[4] = {0};
    qatomic_set(&readers_ready, 0); qatomic_set(&readers_stop, 0);
    qemu_event_init(&reader_start, false);
    for (unsigned reader = 0; reader < G_N_ELEMENTS(readers); reader++) {
        qemu_thread_create(&readers[reader].thread, "topology-reader", read_views, &readers[reader], QEMU_THREAD_JOINABLE);
    }
    for (unsigned wait = 0; wait < 10000 && qatomic_read(&readers_ready) != 4; wait++) { g_usleep(1000); }
    CHECK(qatomic_read(&readers_ready) == 4);
    qemu_event_set(&reader_start);
    for (unsigned turn = 0; turn < 128; turn++) {
        b_on = turn & 1; b_base = (turn % 24) * 64;
        memory_region_transaction_begin();
        memory_region_set_enabled(&b, b_on); memory_region_set_address(&b, b_base);
        memory_region_transaction_commit();
    }
    qatomic_set(&readers_stop, 1);
    for (unsigned reader = 0; reader < G_N_ELEMENTS(readers); reader++) {
        qemu_thread_join(&readers[reader].thread);
        CHECK(readers[reader].valid && readers[reader].iterations >= 256);
        parallel_iterations += readers[reader].iterations;
    }
    qemu_event_destroy(&reader_start);
}

static void probe(AddressSpace *as, MemoryRegion *r, hwaddr address,
                    MemoryRegion *expected, hwaddr offset, bool ro, bool nv)
{
    MemoryRegionSection section = memory_region_find(r, address, 1);
    CHECK(section.mr == expected);
    if (!expected) { CHECK(!int128_nz(section.size)); return; }
    CHECK(int128_eq(section.size, int128_one()));
    CHECK(section.offset_within_region == offset);
    CHECK(section.readonly == ro && section.nonvolatile == nv);
    uint32_t value = 0;
    CHECK(address_space_read(as, address, MEMTXATTRS_UNSPECIFIED, &value, sizeof(value)) == MEMTX_OK);
    CHECK(value == (uint32_t)(((uintptr_t)expected->opaque * UINT64_C(0x01010101)) ^ offset));
    memory_region_unref(section.mr);
}

static bool hash_range(Int128 begin, Int128 length, const MemoryRegion *mr,
                       hwaddr offset, void *opaque)
{
    MemoryRegion *r = opaque;
    MemoryRegionSection section = memory_region_find(r, int128_get64(begin), 1);
    CHECK(section.mr == mr && section.offset_within_region == offset);
    hash_word(int128_gethi(begin)); hash_word(int128_getlo(begin));
    hash_word(int128_gethi(length)); hash_word(int128_getlo(length));
    hash_word((uintptr_t)mr->opaque); hash_word(offset);
    hash_word(section.readonly); hash_word(section.nonvolatile);
    memory_region_unref(section.mr);
    return false;
}

typedef struct LookupOracle {
    Int128 start, end;
    MemoryRegionSection expected;
} LookupOracle;

static bool lookup_oracle_range(Int128 begin, Int128 length,
                                const MemoryRegion *mr, hwaddr offset, void *opaque)
{
    LookupOracle *oracle = opaque;
    Int128 end = int128_add(begin, length);
    if (int128_ge(oracle->start, end) || int128_le(oracle->end, begin)) {
        return false;
    }
    Int128 first = int128_max(begin, oracle->start);
    oracle->expected.mr = (MemoryRegion *)mr;
    oracle->expected.offset_within_address_space = int128_get64(first);
    oracle->expected.offset_within_region = offset + int128_get64(int128_sub(first, begin));
    oracle->expected.size = int128_sub(int128_min(end, oracle->end), first);
    return true;
}

static void lookup_queries(FlatView *view)
{
    const uint64_t sizes[] = { 0, 1, 17, 0x100, 0x1000, 0x8000, UINT64_MAX };
    const hwaddr starts[] = { 0, 1, 0xff, 0x100, 0x101, 0x3ff, 0x400,
        0x5ff, 0x600, 0x7ff, 0x800, 0x11ff, 0x1200, 0x1fff, 0x2000,
        0x2fff, 0x3000, 0x3fff, 0x4000, UINT64_MAX };
    for (unsigned i = 0; i < G_N_ELEMENTS(starts); i++) {
        for (unsigned j = 0; j < G_N_ELEMENTS(sizes); j++) {
            LookupOracle oracle = { .start = int128_make64(starts[i]),
                .end = int128_add(int128_make64(starts[i]), int128_make64(sizes[j])) };
            flatview_for_each_range(view, lookup_oracle_range, &oracle);
            MemoryRegionSection actual = memory_region_find(&root, starts[i], sizes[j]);
            CHECK(actual.mr == oracle.expected.mr);
            CHECK(int128_eq(actual.size, oracle.expected.size));
            if (actual.mr) {
                CHECK(actual.offset_within_address_space == oracle.expected.offset_within_address_space);
                CHECK(actual.offset_within_region == oracle.expected.offset_within_region);
                memory_region_unref(actual.mr);
            }
        }
    }
}

static void snapshot_small(void)
{
    snapshots++;
    for (hwaddr address = 0; address < 0x4000; address += 32) {
        MemoryRegion *expected = NULL;
        hwaddr offset = 0;
        bool ro = root_ro, nv = root_nv;
        if (address >= 0x2000 && address < 0x3000 && alias_on && a_on &&
            alias_offset + address - 0x2000 < 0x2000) {
            expected = &a; offset = alias_offset + address - 0x2000; ro |= a_ro || alias_ro;
        } else if (address >= 0x3000 && a_on) {
            expected = &a; offset = address - 0x2000; ro |= a_ro;
        } else if (container_on && address >= 0x1200 && address < 0x2000) {
            expected = &c; offset = address - 0x1200;
        } else if (b_on && address >= b_base && address - b_base < 0x400) {
            expected = &b; offset = address - b_base;
        } else if (a_on && address >= a_base && address - a_base < 0x2000) {
            expected = &a; offset = address - a_base; ro |= a_ro;
        } else if (address >= 0x600 && address < 0x800) {
            expected = &low; offset = address - 0x600;
        }
        probe(&space, &root, address, expected, offset, ro, nv);
    }
    rcu_read_lock();
    FlatView *view = address_space_to_flatview(&space);
    lookup_queries(view);
    hash_word(view->nr);
    flatview_for_each_range(view, hash_range, &root);
    rcu_read_unlock();
}

static void small_graph(void)
{
    memory_region_init(&root, NULL, "topology-root", 0x4000);
    memory_region_init_io(&a, NULL, &io, (void *)1, "topology-a", 0x2000);
    memory_region_init_io(&b, NULL, &io, (void *)2, "topology-b", 0x400);
    memory_region_init_io(&c, NULL, &io, (void *)3, "topology-c", 0x1000);
    memory_region_init_io(&low, NULL, &io, (void *)4, "topology-low", 0x200);
    memory_region_init(&container, NULL, "topology-container", 0x1000);
    memory_region_add_subregion(&container, 0x200, &c);
    memory_region_init_alias(&alias1, NULL, "topology-alias1", &a, 0, 0x1000);
    memory_region_init_alias(&alias2, NULL, "topology-alias2", &a, 0x1000, 0x1000);
    memory_region_add_subregion_overlap(&root, 0, &a, 0);
    memory_region_add_subregion_overlap(&root, 0x100, &b, 2);
    memory_region_add_subregion_overlap(&root, 0x1000, &container, 3);
    memory_region_add_subregion_overlap(&root, 0x2000, &alias1, 4);
    memory_region_add_subregion_overlap(&root, 0x3000, &alias2, 4);
    memory_region_add_subregion_overlap(&root, 0x600, &low, -1);
    address_space_init(&space, &root, "topology-test");
    snapshot_small();
    unsigned merged = address_space_to_flatview(&space)->nr;
    memory_region_set_unmergeable(&alias1, true);
    CHECK(address_space_to_flatview(&space)->nr == merged + 1);
    snapshot_small();
    memory_region_set_unmergeable(&a, true);
    snapshot_small();
    memory_region_set_unmergeable(&alias1, false);
    memory_region_set_unmergeable(&a, false);
    uint32_t random = 0x7123965;
    for (unsigned turn = 0; turn < 64; turn++) {
        random = random * 1664525u + 1013904223u;
        a_on = !(random & 1); b_on = !(random & 2); container_on = !(random & 4);
        alias_on = !(random & 8); root_ro = !!(random & 16); a_ro = !!(random & 32);
        alias_ro = !!(random & 64); root_nv = !!(random & 128);
        a_base = (random & 256) ? 0x800 : 0;
        b_base = ((random >> 12) % 240) * 64;
        alias_offset = (random & 512) ? 0x1800 : 0;
        memory_region_transaction_begin();
        memory_region_set_enabled(&a, a_on); memory_region_set_enabled(&b, b_on);
        memory_region_set_enabled(&container, container_on); memory_region_set_enabled(&alias1, alias_on);
        memory_region_set_readonly(&root, root_ro); memory_region_set_readonly(&a, a_ro);
        memory_region_set_readonly(&alias1, alias_ro); memory_region_set_nonvolatile(&root, root_nv);
        memory_region_set_address(&a, a_base); memory_region_set_address(&b, b_base);
        memory_region_set_alias_offset(&alias1, alias_offset);
        memory_region_transaction_commit();
        snapshot_small();
    }
    ownership_stress();
    snapshot_small();
    memory_region_set_enabled(&root, false);
    CHECK(address_space_to_flatview(&space)->nr == 0);
    address_space_destroy(&space);
}

static MemoryRegion wide_root, wide_leaf, wide_alias;
static AddressSpace wide_space;
static void snapshot_view(AddressSpace *as, MemoryRegion *region)
{
    snapshots++;
    rcu_read_lock();
    FlatView *view = address_space_to_flatview(as);
    hash_word(view->nr);
    flatview_for_each_range(view, hash_range, region);
    rcu_read_unlock();
}
static void wide_graph(void)
{
    memory_region_init(&wide_root, NULL, "topology-wide-root", UINT64_MAX);
    memory_region_init_io(&wide_leaf, NULL, &io, (void *)7, "topology-wide-leaf", UINT64_MAX);
    memory_region_add_subregion(&wide_root, 0, &wide_leaf);
    address_space_init(&wide_space, &wide_root, "topology-wide");
    rcu_read_lock();
    flatview_for_each_range(address_space_to_flatview(&wide_space), hash_range, &wide_root);
    rcu_read_unlock();
    memory_region_init_alias(&wide_alias, NULL, "topology-wide-alias", &wide_leaf, UINT64_MAX - 4095, 4096);
    memory_region_add_subregion_overlap(&wide_root, 0x8000, &wide_alias, 10);
    probe(&wide_space, &wide_root, 0x8000, &wide_leaf, UINT64_MAX - 4095, false, false);
    probe(&wide_space, &wide_root, 0x8fe0, &wide_leaf, UINT64_MAX - 31, false, false);
    rcu_read_lock();
    flatview_for_each_range(address_space_to_flatview(&wide_space), hash_range, &wide_root);
    rcu_read_unlock();
    memory_region_del_subregion(&wide_root, &wide_alias);
    address_space_destroy(&wide_space);
}
static MemoryRegion nested_root, hidden, nested_leaf, inner, outer, rom;
static AddressSpace nested_space;
static void nested_graph(void)
{
    memory_region_init(&nested_root, NULL, "topology-nested-root", 0x2000);
    memory_region_init(&hidden, NULL, "topology-hidden", 0x10000);
    memory_region_init_io(&nested_leaf, NULL, &io, (void *)9, "topology-nested-leaf", 0x1000);
    memory_region_add_subregion(&hidden, 0x4000, &nested_leaf);
    memory_region_init_alias(&inner, NULL, "topology-inner", &nested_leaf, 0x200, 0x800);
    memory_region_add_subregion(&hidden, 0x6000, &inner);
    memory_region_set_readonly(&inner, true);
    memory_region_init_alias(&outer, NULL, "topology-outer", &inner, 0x100, 0x1000);
    memory_region_set_nonvolatile(&outer, true);
    memory_region_add_subregion(&nested_root, 0x800, &outer);
    address_space_init(&nested_space, &nested_root, "topology-nested");
    probe(&nested_space, &nested_root, 0x800, &nested_leaf, 0x300, true, true);
    probe(&nested_space, &nested_root, 0xee0, &nested_leaf, 0x9e0, true, true);
    probe(&nested_space, &nested_root, 0xf00, NULL, 0, false, false);
    snapshot_view(&nested_space, &nested_root);
    memory_region_set_alias_offset(&inner, 0xe00);
    probe(&nested_space, &nested_root, 0x800, &nested_leaf, 0xf00, true, true);
    probe(&nested_space, &nested_root, 0x900, NULL, 0, false, false);
    snapshot_view(&nested_space, &nested_root);
    memory_region_set_enabled(&inner, false);
    CHECK(address_space_to_flatview(&nested_space)->nr == 0);
    snapshot_view(&nested_space, &nested_root);
    memory_region_set_enabled(&inner, true);
    memory_region_set_size(&outer, 0);
    CHECK(address_space_to_flatview(&nested_space)->nr == 0);
    snapshot_view(&nested_space, &nested_root);
    memory_region_set_size(&outer, 0x1000);
    snapshot_view(&nested_space, &nested_root);
    Error *error = NULL;
    CHECK(memory_region_init_rom_device_nomigrate(&rom, NULL, &io, (void *)10, "topology-rom", 0x1000, &error) && !error);
    memset(memory_region_get_ram_ptr(&rom), 0x4d, 0x1000);
    memory_region_add_subregion(&nested_root, 0x1000, &rom);
    uint32_t value = 0;
    CHECK(address_space_read(&nested_space, 0x1000, MEMTXATTRS_UNSPECIFIED, &value, sizeof(value)) == MEMTX_OK && value == 0x4d4d4d4d);
    snapshot_view(&nested_space, &nested_root);
    memory_region_rom_device_set_romd(&rom, false);
    CHECK(address_space_read(&nested_space, 0x1000, MEMTXATTRS_UNSPECIFIED, &value, sizeof(value)) == MEMTX_OK && value == 0x0a0a0a0a);
    snapshot_view(&nested_space, &nested_root);
    memory_region_rom_device_set_romd(&rom, true);
    CHECK(address_space_read(&nested_space, 0x1000, MEMTXATTRS_UNSPECIFIED, &value, sizeof(value)) == MEMTX_OK && value == 0x4d4d4d4d);
    snapshot_view(&nested_space, &nested_root);
    address_space_destroy(&nested_space);
}
typedef struct PublicationListener {
    MemoryListener listener;
    FlatView *before;
    unsigned begins, commits, additions, deletions;
    bool inspecting;
} PublicationListener;
static void publication_begin(MemoryListener *listener)
{
    PublicationListener *state = container_of(listener, PublicationListener, listener);
    state->begins++;
}
static void publication_commit(MemoryListener *listener)
{
    PublicationListener *state = container_of(listener, PublicationListener, listener);
    state->commits++;
}
static void publication_add(MemoryListener *listener, MemoryRegionSection *section)
{
    PublicationListener *state = container_of(listener, PublicationListener, listener);
    state->additions++;
    if (state->inspecting) {
        CHECK(address_space_to_flatview(listener->address_space) == state->before);
        CHECK(section->mr && int128_nz(section->size));
    }
}
static void publication_del(MemoryListener *listener, MemoryRegionSection *section)
{
    PublicationListener *state = container_of(listener, PublicationListener, listener);
    state->deletions++;
    if (state->inspecting) {
        CHECK(address_space_to_flatview(listener->address_space) == state->before);
        CHECK(section->mr && int128_nz(section->size));
    }
}
static void publication_contracts(void)
{
    static MemoryRegion shared_root, shared_leaf, shared_alias;
    static AddressSpace shared_spaces[2];
    static PublicationListener states[2];
    memory_region_init(&shared_root, NULL, "publication-root", 0x1000);
    memory_region_init_io(&shared_leaf, NULL, &io, (void *)11, "publication-leaf", 0x1000);
    memory_region_add_subregion(&shared_root, 0, &shared_leaf);
    memory_region_init_alias(&shared_alias, NULL, "publication-alias", &shared_root, 0, 0x1000);
    address_space_init(&shared_spaces[0], &shared_root, "publication-a");
    address_space_init(&shared_spaces[1], &shared_alias, "publication-b");
    FlatView *held = address_space_get_flatview(&shared_spaces[0]);
    CHECK(held == address_space_to_flatview(&shared_spaces[1]));
    CHECK(held->root == &shared_leaf && held->nr == 1);
    for (unsigned index = 0; index < 2; index++) {
        states[index].listener = (MemoryListener) { .begin = publication_begin,
            .commit = publication_commit, .region_add = publication_add, .region_del = publication_del };
        memory_listener_register(&states[index].listener, &shared_spaces[index]);
        states[index].begins = states[index].commits = 0;
        states[index].additions = states[index].deletions = 0;
        states[index].before = held;
        states[index].inspecting = true;
    }
    memory_region_transaction_begin();
    memory_region_transaction_begin();
    memory_region_set_enabled(&shared_leaf, false);
    memory_region_transaction_commit();
    for (unsigned index = 0; index < 2; index++) {
        CHECK(address_space_to_flatview(&shared_spaces[index]) == held);
        CHECK(states[index].begins == 0 && states[index].commits == 0 && states[index].deletions == 0);
    }
    memory_region_transaction_commit();
    FlatView *empty = address_space_to_flatview(&shared_spaces[0]);
    CHECK(empty != held && empty->nr == 0 && !empty->root);
    CHECK(empty == address_space_to_flatview(&shared_spaces[1]));
    CHECK(held->root == &shared_leaf && held->nr == 1);
    for (unsigned index = 0; index < 2; index++) {
        CHECK(states[index].begins == 1 && states[index].commits == 1);
        CHECK(states[index].deletions == 1 && states[index].additions == 0);
        states[index].before = empty;
    }
    memory_region_transaction_begin();
    memory_region_transaction_commit();
    CHECK(empty == address_space_to_flatview(&shared_spaces[0]));
    CHECK(states[0].begins == 1 && states[1].begins == 1);
    memory_region_set_enabled(&shared_leaf, true);
    FlatView *restored = address_space_to_flatview(&shared_spaces[0]);
    CHECK(restored != empty && restored != held && restored->nr == 1);
    CHECK(restored == address_space_to_flatview(&shared_spaces[1]));
    hwaddr offset = 0, length = 4;
    CHECK(flatview_translate(held, 0, &offset, &length, false, MEMTXATTRS_UNSPECIFIED) == &shared_leaf && offset == 0);
    for (unsigned index = 0; index < 2; index++) {
        CHECK(states[index].begins == 2 && states[index].commits == 2);
        CHECK(states[index].additions == 1 && states[index].deletions == 1);
        states[index].inspecting = false;
        memory_listener_unregister(&states[index].listener);
        address_space_destroy(&shared_spaces[index]);
    }
    flatview_unref(held);
    fprintf(stdout, "memory publication: spaces=2 listeners=2 nested=1 noop=1 retained=1\n");
}

typedef struct UpdateListener { MemoryListener listener; char id; } UpdateListener;
static char update_trace[256];
static unsigned update_trace_size;
static bool update_recording;
static FlatView *update_before;
static void update_event(MemoryListener *listener, char event, MemoryRegionSection *section)
{
    if (!update_recording) { return; }
    UpdateListener *state = container_of(listener, UpdateListener, listener);
    CHECK(update_trace_size + 2 < sizeof(update_trace));
    update_trace[update_trace_size++] = event;
    update_trace[update_trace_size++] = state->id;
    update_trace[update_trace_size] = 0;
    if (section && event != 'e' && event != 'f') {
        CHECK(section->mr && int128_nz(section->size));
        CHECK(address_space_to_flatview(listener->address_space) == update_before);
    }
}
static void update_begin(MemoryListener *listener) { update_event(listener, 'b', NULL); }
static void update_commit(MemoryListener *listener) { update_event(listener, 'c', NULL); }
static void update_add(MemoryListener *listener, MemoryRegionSection *s) { update_event(listener, 'a', s); }
static void update_del(MemoryListener *listener, MemoryRegionSection *s) { update_event(listener, 'd', s); }
static void update_nop(MemoryListener *listener, MemoryRegionSection *s) { update_event(listener, 'n', s); }
static void update_start(MemoryListener *listener, MemoryRegionSection *s, int old, int next)
{
    if (update_recording) { CHECK(old == 0 && next == (1 << DIRTY_MEMORY_VGA)); }
    update_event(listener, 's', s);
}
static void update_stop(MemoryListener *listener, MemoryRegionSection *s, int old, int next)
{
    if (update_recording) { CHECK(old == (1 << DIRTY_MEMORY_VGA) && next == 0); }
    update_event(listener, 't', s);
}
static void update_event_add(MemoryListener *listener, MemoryRegionSection *s,
                             bool match, uint64_t data, EventNotifier *notifier)
{ update_event(listener, 'e', s); }
static void update_event_del(MemoryListener *listener, MemoryRegionSection *s,
                             bool match, uint64_t data, EventNotifier *notifier)
{ update_event(listener, 'f', s); }
static void update_expect(const char *expected)
{
    if (strcmp(update_trace, expected)) {
        fprintf(stderr, "update trace: %s expected: %s\n", update_trace, expected);
    }
    CHECK(!strcmp(update_trace, expected));
    update_trace_size = 0;
    update_trace[0] = 0;
}
static void update_contracts(void)
{
    static MemoryRegion update_root, update_leaf, update_peer;
    static AddressSpace update_space;
    static UpdateListener states[2];
    EventNotifier notifier;
    memory_region_init(&update_root, NULL, "updates-root", 0x1000);
    memory_region_init_io(&update_leaf, NULL, &io, (void *)12, "updates-leaf", 0x100);
    memory_region_add_subregion(&update_root, 0x100, &update_leaf);
    address_space_init(&update_space, &update_root, "updates-space");
    for (unsigned index = 0; index < 2; index++) {
        states[index].id = '0' + index;
        states[index].listener = (MemoryListener) { .priority = 10 + index,
            .begin = update_begin, .commit = update_commit,
            .region_add = update_add, .region_del = update_del, .region_nop = update_nop,
            .log_start = update_start, .log_stop = update_stop,
            .eventfd_add = update_event_add, .eventfd_del = update_event_del };
        memory_listener_register(&states[index].listener, &update_space);
    }
    update_recording = true;
    update_before = address_space_to_flatview(&update_space);
    memory_region_set_readonly(&update_leaf, true);
    update_expect("b0b1d1d0a0a1c0c1");
    update_before = address_space_to_flatview(&update_space);
    memory_region_set_log(&update_leaf, true, DIRTY_MEMORY_VGA);
    update_expect("b0b1n0n1s0s1c0c1");
    update_before = address_space_to_flatview(&update_space);
    memory_region_set_log(&update_leaf, false, DIRTY_MEMORY_VGA);
    update_expect("b0b1n0n1t1t0c0c1");
    update_before = address_space_to_flatview(&update_space);
    memory_region_transaction_begin();
    memory_region_set_address(&update_leaf, 0x200);
    memory_region_set_size(&update_leaf, 0x80);
    memory_region_transaction_commit();
    update_expect("b0b1d1d0a0a1c0c1");
    update_before = address_space_to_flatview(&update_space);
    CHECK(event_notifier_init(&notifier, false) == 0);
    memory_region_add_eventfd(&update_leaf, 0, 4, false, 0, &notifier);
    update_expect("e1e0");
    CHECK(address_space_to_flatview(&update_space) == update_before);
    memory_region_del_eventfd(&update_leaf, 0, 4, false, 0, &notifier);
    update_expect("f0f1");
    CHECK(address_space_to_flatview(&update_space) == update_before);
    event_notifier_cleanup(&notifier);
    memory_region_transaction_begin();
    memory_region_transaction_commit();
    update_expect("");
    update_before = address_space_to_flatview(&update_space);
    memory_region_init_io(&update_peer, NULL, &io, (void *)13, "updates-peer", 0x80);
    memory_region_add_subregion(&update_root, 0x400, &update_peer);
    update_expect("b0b1n0n1a0a1c0c1");
    update_before = address_space_to_flatview(&update_space);
    memory_region_set_address(&update_leaf, 0x600);
    update_expect("b0b1d1d0n0n1a0a1c0c1");
    update_before = address_space_to_flatview(&update_space);
    memory_region_del_subregion(&update_root, &update_peer);
    update_expect("b0b1d1d0n0n1c0c1");
    update_recording = false;
    for (unsigned index = 0; index < 2; index++) {
        memory_listener_unregister(&states[index].listener);
    }
    address_space_destroy(&update_space);
    fprintf(stdout, "memory updates: priorities=2 mapping=5 logging=2 eventfd=2 noop=1\n");
}

static void listener_coalesced_add(MemoryListener *listener, MemoryRegionSection *section,
                                    hwaddr address, hwaddr length)
{
    if (update_recording) { CHECK(address == 0x120 && length == 0x10); }
    update_event(listener, 'q', section);
}
static void listener_coalesced_del(MemoryListener *listener, MemoryRegionSection *section,
                                    hwaddr address, hwaddr length)
{
    if (update_recording) { CHECK(address == 0x120 && length == 0x10); }
    update_event(listener, 'r', section);
}
static void listener_contracts(void)
{
    static MemoryRegion replay_root, replay_leaf;
    static AddressSpace replay_space;
    static UpdateListener states[3];
    EventNotifier notifier;
    memory_region_init(&replay_root, NULL, "listeners-root", 0x1000);
    memory_region_init_io(&replay_leaf, NULL, &io, (void *)14, "listeners-leaf", 0x100);
    memory_region_add_subregion(&replay_root, 0x100, &replay_leaf);
    memory_region_add_coalescing(&replay_leaf, 0x20, 0x10);
    memory_region_set_log(&replay_leaf, true, DIRTY_MEMORY_VGA);
    address_space_init(&replay_space, &replay_root, "listeners-space");
    CHECK(event_notifier_init(&notifier, false) == 0);
    update_before = address_space_to_flatview(&replay_space);
    update_recording = true;
    for (unsigned index = 0; index < 3; index++) {
        states[index].id = '0' + index;
        states[index].listener = (MemoryListener) { .priority = index ? 10 : 20,
            .begin = update_begin, .commit = update_commit,
            .region_add = update_add, .region_del = update_del, .region_nop = update_nop,
            .log_start = update_start, .log_stop = update_stop,
            .eventfd_add = update_event_add, .eventfd_del = update_event_del,
            .coalesced_io_add = listener_coalesced_add, .coalesced_io_del = listener_coalesced_del };
        memory_listener_register(&states[index].listener, &replay_space);
        update_expect(index == 0 ? "b0a0q0s0c0" : index == 1 ? "b1a1q1s1e1c1" : "b2a2q2s2e2c2");
        CHECK(replay_space.ioeventfd_notifiers == index + 1);
        if (index == 0) {
            memory_region_add_eventfd(&replay_leaf, 0, 4, false, 0, &notifier);
            update_expect("e0");
        }
    }
    CHECK(QTAILQ_FIRST(&replay_space.listeners) == &states[1].listener);
    CHECK(QTAILQ_NEXT(&states[1].listener, link_as) == &states[2].listener);
    CHECK(QTAILQ_LAST(&replay_space.listeners) == &states[0].listener);
    memory_listener_unregister(&states[1].listener);
    update_expect("b1t1r1d1f1c1");
    CHECK(!states[1].listener.address_space && replay_space.ioeventfd_notifiers == 2);
    memory_listener_unregister(&states[1].listener);
    update_expect("");
    memory_listener_register(&states[1].listener, &replay_space);
    update_expect("b1a1q1s1e1c1");
    CHECK(QTAILQ_FIRST(&replay_space.listeners) == &states[2].listener);
    CHECK(QTAILQ_NEXT(&states[2].listener, link_as) == &states[1].listener);
    memory_region_set_log(&replay_leaf, false, DIRTY_MEMORY_VGA);
    update_expect("b2b1b0n2n1n0t0t1t2c2c1c0");
    update_before = address_space_to_flatview(&replay_space);
    address_space_remove_listeners(&replay_space);
    update_expect("b2r2d2f2c2b1r1d1f1c1b0r0d0f0c0");
    CHECK(QTAILQ_EMPTY(&replay_space.listeners) && replay_space.ioeventfd_notifiers == 0);
    for (unsigned index = 0; index < 3; index++) { CHECK(!states[index].listener.address_space); }
    address_space_remove_listeners(&replay_space);
    update_expect("");
    update_recording = false;
    memory_region_del_eventfd(&replay_leaf, 0, 4, false, 0, &notifier);
    event_notifier_cleanup(&notifier);
    address_space_destroy(&replay_space);
    fprintf(stdout, "memory listeners: replay=3 equalPriority=1 reregister=1 idempotent=1 bulk=1\n");
}

typedef struct QueryVisit { unsigned count, limit; } QueryVisit;
static bool query_visit(Int128 begin, Int128 length, const MemoryRegion *mr,
                          hwaddr offset, void *opaque)
{
    QueryVisit *visit = opaque;
    CHECK(mr && int128_gt(length, int128_zero()));
    return ++visit->count >= visit->limit;
}
static void query_contracts(void)
{
    static MemoryRegion query_root, query_container, query_leaf, query_peer, orphan;
    static AddressSpace query_space;
    memory_region_init(&query_root, NULL, "query-root", 0x1000);
    memory_region_init(&query_container, NULL, "query-container", 0x100);
    memory_region_init_io(&query_leaf, NULL, &io, (void *)15, "query-leaf", 0x40);
    memory_region_init_io(&query_peer, NULL, &io, (void *)16, "query-peer", 0x80);
    memory_region_init(&orphan, NULL, "query-orphan", 0x100);
    memory_region_set_readonly(&query_container, true);
    memory_region_set_nonvolatile(&query_root, true);
    memory_region_add_subregion(&query_container, 0x10, &query_leaf);
    memory_region_add_subregion(&query_root, 0x200, &query_container);
    memory_region_add_subregion(&query_root, 0x400, &query_peer);
    address_space_init(&query_space, &query_root, "query-space");
    MemoryRegionSection source = memory_region_find(&query_leaf, 3, 0x100);
    CHECK(source.mr == &query_leaf && source.offset_within_address_space == 0x213);
    CHECK(source.offset_within_region == 3 && int128_eq(source.size, int128_make64(0x3d)));
    CHECK(source.readonly && source.nonvolatile);
    MemoryRegionSection relative = memory_region_find(&query_container, 0x13, 0x100);
    CHECK(relative.mr == source.mr && relative.fv == source.fv);
    CHECK(relative.offset_within_region == source.offset_within_region && int128_eq(relative.size, source.size));
    memory_region_unref(relative.mr);
    FlatView *held = address_space_get_flatview(&query_space);
    unsigned references = qatomic_read(&held->ref);
    MemoryRegionSection *copy = memory_region_section_new_copy(&source);
    CHECK(qatomic_read(&held->ref) == references + 1 && copy != &source);
    CHECK(copy->mr == source.mr && copy->fv == held && copy->readonly && copy->nonvolatile);
    memory_region_unref(source.mr);
    QueryVisit visit = { .limit = 1 };
    flatview_for_each_range(held, query_visit, &visit);
    CHECK(visit.count == 1);
    visit = (QueryVisit) { .limit = UINT_MAX };
    flatview_for_each_range(held, query_visit, &visit);
    CHECK(visit.count == 2);
    MemoryRegionSection shape = { .fv = held };
    MemoryRegionSection *view_only = memory_region_section_new_copy(&shape);
    CHECK(!view_only->mr && view_only->fv == held && qatomic_read(&held->ref) == references + 2);
    memory_region_section_free_copy(view_only);
    CHECK(qatomic_read(&held->ref) == references + 1);
    shape = (MemoryRegionSection) { .mr = &query_leaf };
    MemoryRegionSection *region_only = memory_region_section_new_copy(&shape);
    CHECK(region_only->mr == &query_leaf && !region_only->fv);
    memory_region_section_free_copy(region_only);
    CHECK(memory_region_present(&query_root, 0x213));
    CHECK(memory_region_present(&query_container, 0x13));
    CHECK(!memory_region_present(&query_leaf, 3));
    CHECK(!memory_region_present(&query_root, 0x300));
    CHECK(!memory_region_present(&orphan, 0));
    MemoryRegionSection missing = memory_region_find(&orphan, 0, 1);
    CHECK(!missing.mr && !missing.fv && !int128_nz(missing.size));
    MemoryRegionSection *empty_copy = memory_region_section_new_copy(&missing);
    CHECK(!empty_copy->mr && !empty_copy->fv && !int128_nz(empty_copy->size));
    memory_region_section_free_copy(empty_copy);
    flatview_unref(held);
    memory_region_set_enabled(&query_leaf, false);
    CHECK(!memory_region_present(&query_root, 0x213));
    CHECK(copy->offset_within_address_space == 0x213 && copy->offset_within_region == 3);
    CHECK(int128_eq(copy->size, int128_make64(0x3d)) && copy->readonly && copy->nonvolatile);
    hwaddr offset = 0x213, length = 4;
    CHECK(flatview_translate(copy->fv, offset, &offset, &length, false, MEMTXATTRS_UNSPECIFIED) == &query_leaf && offset == 3);
    memory_region_section_free_copy(copy);
    memory_region_set_enabled(&query_peer, false);
    held = address_space_get_flatview(&query_space);
    visit = (QueryVisit) { .limit = 1 };
    flatview_for_each_range(held, query_visit, &visit);
    CHECK(visit.count == 0);
    flatview_unref(held);
    address_space_destroy(&query_space);
    fprintf(stdout, "memory queries: relative=2 copyShapes=4 retained=1 earlyStop=1 empty=1\n");
}

typedef struct EventRecord {
    unsigned listener;
    bool adding, match;
    hwaddr address, size;
    uint64_t data;
    EventNotifier *notifier;
} EventRecord;
typedef struct EventListener { MemoryListener listener; unsigned id; } EventListener;
static EventRecord event_records[64];
static unsigned event_record_count;
static void event_record(MemoryListener *listener, MemoryRegionSection *section,
                          bool match, uint64_t data, EventNotifier *notifier, bool adding)
{
    CHECK(event_record_count < G_N_ELEMENTS(event_records));
    CHECK(!section->mr && section->fv == address_space_to_flatview(listener->address_space));
    EventListener *state = container_of(listener, EventListener, listener);
    event_records[event_record_count++] = (EventRecord) { .listener = state->id,
        .adding = adding, .match = match, .address = section->offset_within_address_space,
        .size = int128_get64(section->size), .data = data, .notifier = notifier };
}
static void event_added(MemoryListener *listener, MemoryRegionSection *section,
                         bool match, uint64_t data, EventNotifier *notifier)
{ event_record(listener, section, match, data, notifier, true); }
static void event_deleted(MemoryListener *listener, MemoryRegionSection *section,
                           bool match, uint64_t data, EventNotifier *notifier)
{ event_record(listener, section, match, data, notifier, false); }
static void event_expect(bool adding, const hwaddr *addresses, unsigned count,
                          unsigned size, bool match, uint64_t data, EventNotifier *notifier)
{
    CHECK(event_record_count == count * 2);
    for (unsigned index = 0; index < count * 2; index++) {
        EventRecord *record = &event_records[index];
        CHECK(record->listener == (adding ? 1 - index % 2 : index % 2));
        CHECK(record->adding == adding && record->address == addresses[index / 2]);
        CHECK(record->size == size && record->match == match && record->data == data);
        CHECK(record->notifier == notifier);
    }
    event_record_count = 0;
}
static void eventfd_contracts(void)
{
    static MemoryRegion event_root, event_leaf, event_alias, event_big;
    static AddressSpace event_space;
    static EventListener states[2];
    static const MemoryRegionOps big_io = { .read = read_tag, .write = write_tag,
        .endianness = DEVICE_BIG_ENDIAN, .valid = { .min_access_size = 1, .max_access_size = 8 },
        .impl = { .min_access_size = 1, .max_access_size = 8 } };
    EventNotifier notifiers[2];
    CHECK(event_notifier_init(&notifiers[0], false) == 0);
    CHECK(event_notifier_init(&notifiers[1], false) == 0);
    memory_region_init(&event_root, NULL, "event-root", 0x1000);
    memory_region_init_io(&event_leaf, NULL, &io, (void *)17, "event-leaf", 0x80);
    memory_region_init_io(&event_big, NULL, &big_io, (void *)18, "event-big", 0x80);
    memory_region_init_alias(&event_alias, NULL, "event-alias", &event_leaf, 0x20, 0x20);
    memory_region_add_subregion(&event_root, 0x100, &event_leaf);
    memory_region_add_subregion(&event_root, 0x400, &event_alias);
    memory_region_add_subregion(&event_root, 0x600, &event_big);
    address_space_init(&event_space, &event_root, "event-space");
    for (unsigned index = 0; index < 2; index++) {
        states[index].id = index;
        states[index].listener = (MemoryListener) { .priority = index,
            .eventfd_add = event_added, .eventfd_del = event_deleted };
        memory_listener_register(&states[index].listener, &event_space);
    }
    const hwaddr matched[] = { 0x124, 0x404 }, any[] = { 0x108 }, wildcard[] = { 0x128, 0x408 }, big[] = { 0x604 };
    FlatView *unchanged = address_space_to_flatview(&event_space);
    memory_region_add_eventfd(&event_leaf, 0x24, 4, true, 0x11223344, &notifiers[0]);
    event_expect(true, matched, 2, 4, true, 0x11223344, &notifiers[0]);
    memory_region_add_eventfd(&event_leaf, 8, 2, false, 0, &notifiers[1]);
    event_expect(true, any, 1, 2, false, 0, &notifiers[1]);
    memory_region_add_eventfd(&event_leaf, 0x28, 0, false, 0, &notifiers[1]);
    event_expect(true, wildcard, 2, 0, false, 0, &notifiers[1]);
    memory_region_add_eventfd(&event_leaf, 0x24, 4, true, 0x11223344, &notifiers[0]);
    event_expect(true, matched, 2, 4, true, 0x11223344, &notifiers[0]);
    memory_region_del_eventfd(&event_leaf, 0x24, 4, true, 0x11223344, &notifiers[0]);
    event_expect(false, matched, 2, 4, true, 0x11223344, &notifiers[0]);
    memory_region_add_eventfd(&event_big, 4, 4, true, 0x11223344, &notifiers[0]);
    event_expect(true, big, 1, 4, true, 0x44332211, &notifiers[0]);
    CHECK(unchanged == address_space_to_flatview(&event_space));
    uint32_t value = 0x11223344;
    CHECK(address_space_write(&event_space, 0x124, MEMTXATTRS_UNSPECIFIED, &value, 4) == MEMTX_OK);
    CHECK(event_notifier_test_and_clear(&notifiers[0]) == 1);
    value = 0x55667788;
    CHECK(address_space_write(&event_space, 0x124, MEMTXATTRS_UNSPECIFIED, &value, 4) == MEMTX_OK);
    CHECK(event_notifier_test_and_clear(&notifiers[0]) == 0);
    CHECK(address_space_write(&event_space, 0x128, MEMTXATTRS_UNSPECIFIED, &value, 1) == MEMTX_OK);
    CHECK(event_notifier_test_and_clear(&notifiers[1]) == 1);
    value = 0x11223344;
    CHECK(address_space_write(&event_space, 0x404, MEMTXATTRS_UNSPECIFIED, &value, 4) == MEMTX_OK);
    CHECK(event_notifier_test_and_clear(&notifiers[0]) == 1);
    CHECK(address_space_write(&event_space, 0x604, MEMTXATTRS_UNSPECIFIED, &value, 4) == MEMTX_OK);
    CHECK(event_notifier_test_and_clear(&notifiers[0]) == 1);
    memory_region_del_eventfd(&event_leaf, 0x28, 0, false, 0, &notifiers[1]);
    event_expect(false, wildcard, 2, 0, false, 0, &notifiers[1]);
    memory_region_del_eventfd(&event_leaf, 8, 2, false, 0, &notifiers[1]);
    event_expect(false, any, 1, 2, false, 0, &notifiers[1]);
    memory_region_set_enabled(&event_leaf, false);
    event_expect(false, matched, 2, 4, true, 0x11223344, &notifiers[0]);
    memory_region_set_enabled(&event_leaf, true);
    event_expect(true, matched, 2, 4, true, 0x11223344, &notifiers[0]);
    memory_region_del_eventfd(&event_leaf, 0x24, 4, true, 0x11223344, &notifiers[0]);
    event_expect(false, matched, 2, 4, true, 0x11223344, &notifiers[0]);
    memory_region_del_eventfd(&event_big, 4, 4, true, 0x11223344, &notifiers[0]);
    event_expect(false, big, 1, 4, true, 0x44332211, &notifiers[0]);
    CHECK(event_leaf.ioeventfd_nb == 0 && event_big.ioeventfd_nb == 0);
    address_space_remove_listeners(&event_space);
    CHECK(event_record_count == 0 && event_space.ioeventfd_notifiers == 0);
    address_space_destroy(&event_space);
    event_notifier_cleanup(&notifiers[0]); event_notifier_cleanup(&notifiers[1]);
    fprintf(stdout, "memory eventfds: alias=2 duplicate=1 wildcard=1 endian=1 signals=4 filter=1 remap=1\n");
}

typedef struct CoalescedRecord { hwaddr address, length; bool adding; } CoalescedRecord;
static CoalescedRecord coalesced_records[16];
static unsigned coalesced_count;
static void coalesced_capture(MemoryListener *listener, MemoryRegionSection *section,
                               hwaddr address, hwaddr length, bool adding)
{
    g_assert(coalesced_count < G_N_ELEMENTS(coalesced_records));
    g_assert(section->mr && section->fv == address_space_to_flatview(listener->address_space));
    coalesced_records[coalesced_count++] = (CoalescedRecord) { address, length, adding };
}
static void coalesced_added(MemoryListener *listener, MemoryRegionSection *section, hwaddr address, hwaddr length)
{ coalesced_capture(listener, section, address, length, true); }
static void coalesced_deleted(MemoryListener *listener, MemoryRegionSection *section, hwaddr address, hwaddr length)
{ coalesced_capture(listener, section, address, length, false); }
static bool coalesced_at(unsigned index, hwaddr address, hwaddr length, bool adding)
{
    return index < coalesced_count && coalesced_records[index].address == address &&
        coalesced_records[index].length == length && coalesced_records[index].adding == adding;
}
static void coalesced_contracts(void)
{
    static MemoryRegion coal_root, coal_leaf, coal_alias;
    static AddressSpace coal_space;
    static MemoryListener listener = { .coalesced_io_add = coalesced_added, .coalesced_io_del = coalesced_deleted };
    bool upstream = !g_strcmp0(g_getenv("LQEMU_TEST_UPSTREAM_MEMORY"), "1");
    memory_region_init(&coal_root, NULL, "coalesced-root", 0x1000);
    memory_region_init_io(&coal_leaf, NULL, &io, (void *)19, "coalesced-leaf", 0x80);
    memory_region_init_alias(&coal_alias, NULL, "coalesced-alias", &coal_leaf, 0x20, 0x20);
    memory_region_add_subregion(&coal_root, 0x100, &coal_leaf);
    memory_region_add_subregion(&coal_root, 0x400, &coal_alias);
    memory_region_add_coalescing(&coal_leaf, 0, 0x10);
    memory_region_add_coalescing(&coal_leaf, 0x24, 0x20);
    address_space_init(&coal_space, &coal_root, "coalesced-space");
    memory_listener_register(&listener, &coal_space);
    CHECK(coalesced_count == (upstream ? 2 : 3));
    CHECK(coalesced_at(0, 0x100, 0x10, true) && coalesced_at(1, 0x124, 0x20, true));
    CHECK(upstream || coalesced_at(2, 0x404, 0x1c, true));
    coalesced_count = 0;
    memory_region_add_coalescing(&coal_leaf, 0x30, 4);
    CHECK(coalesced_count == 2 && coalesced_at(0, 0x130, 4, true) && coalesced_at(1, 0x410, 4, true));
    CHECK(coal_leaf.flush_coalesced_mmio);
    memory_region_clear_flush_coalesced(&coal_leaf);
    CHECK(coal_leaf.flush_coalesced_mmio);
    coalesced_count = 0;
    memory_listener_unregister(&listener);
    CHECK(coalesced_count == (upstream ? 3 : 5));
    CHECK(coalesced_at(0, 0x100, 0x10, false) && coalesced_at(1, 0x124, 0x20, false) && coalesced_at(2, 0x130, 4, false));
    CHECK(upstream || (coalesced_at(3, 0x404, 0x1c, false) && coalesced_at(4, 0x410, 4, false)));
    memory_region_clear_coalescing(&coal_leaf);
    CHECK(QTAILQ_EMPTY(&coal_leaf.coalesced) && !coal_leaf.flush_coalesced_mmio);
    memory_region_set_flush_coalesced(&coal_leaf);
    memory_region_clear_flush_coalesced(&coal_leaf);
    CHECK(!coal_leaf.flush_coalesced_mmio);
    memory_region_set_coalescing(&coal_leaf);
    coalesced_count = 0;
    memory_listener_register(&listener, &coal_space);
    CHECK(coalesced_count == 2 && coalesced_at(0, 0x100, 0x80, true) && coalesced_at(1, 0x400, 0x20, true));
    coalesced_count = 0;
    memory_listener_unregister(&listener);
    CHECK(coalesced_count == 2 && coalesced_at(0, 0x100, 0x80, false) && coalesced_at(1, 0x400, 0x20, false));
    memory_region_clear_coalescing(&coal_leaf);
    address_space_destroy(&coal_space);
    fprintf(stdout, "memory coalesced: clipping=1 live=1 flush=1 replay=%s\n", upstream ? "legacy-gap" : "complete");
}

static void graph_find(MemoryRegion *root, hwaddr address, MemoryRegion *expected, hwaddr offset)
{
    MemoryRegionSection section = memory_region_find(root, address, 1);
    CHECK(section.mr == expected);
    CHECK(!expected || section.offset_within_region == offset);
    if (section.mr) { memory_region_unref(section.mr); }
}
static void graph_contracts(void)
{
    static MemoryRegion graph_root, leaf_a, leaf_b, leaf_c, target, link_a, link_b;
    static AddressSpace graph_space;
    memory_region_init(&graph_root, NULL, "graph-root", 0x1000);
    memory_region_init_io(&leaf_a, NULL, &io, (void *)20, "graph-a", 0x100);
    memory_region_init_io(&leaf_b, NULL, &io, (void *)21, "graph-b", 0x100);
    memory_region_init_io(&leaf_c, NULL, &io, (void *)22, "graph-c", 0x100);
    memory_region_init_io(&target, NULL, &io, (void *)23, "graph-target", 0x100);
    memory_region_init_alias(&link_a, NULL, "graph-link-a", &target, 0x10, 0x80);
    memory_region_init_alias(&link_b, NULL, "graph-link-b", &link_a, 8, 0x40);
    address_space_init(&graph_space, &graph_root, "graph-space");
    memory_region_add_subregion_overlap(&graph_root, 0x100, &leaf_a, 5);
    memory_region_add_subregion_overlap(&graph_root, 0x100, &leaf_b, 5);
    graph_find(&graph_root, 0x100, &leaf_b, 0);
    CHECK(QTAILQ_FIRST(&graph_root.subregions) == &leaf_b);
    memory_region_set_address(&leaf_a, 0x200);
    memory_region_set_address(&leaf_a, 0x100);
    graph_find(&graph_root, 0x100, &leaf_a, 0);
    CHECK(QTAILQ_FIRST(&graph_root.subregions) == &leaf_a);
    memory_region_add_subregion_overlap(&graph_root, 0x100, &leaf_c, 10);
    graph_find(&graph_root, 0x100, &leaf_c, 0);
    memory_region_set_enabled(&leaf_c, false);
    graph_find(&graph_root, 0x100, &leaf_a, 0);
    memory_region_del_subregion(&graph_root, &leaf_a);
    graph_find(&graph_root, 0x100, &leaf_b, 0);
    CHECK(!leaf_a.container && !memory_region_is_mapped(&leaf_a));
    memory_region_add_subregion(&graph_root, 0x100, &leaf_a);
    CHECK(leaf_a.priority == 0);
    graph_find(&graph_root, 0x100, &leaf_b, 0);
    memory_region_del_subregion(&graph_root, &leaf_b);
    graph_find(&graph_root, 0x100, &leaf_a, 0);
    memory_region_add_subregion(&graph_root, 0x400, &link_b);
    CHECK(link_a.mapped_via_alias == 1 && target.mapped_via_alias == 1);
    CHECK(memory_region_is_mapped(&link_a) && memory_region_is_mapped(&target));
    graph_find(&graph_root, 0x400, &target, 0x18);
    memory_region_set_address(&link_b, 0x500);
    CHECK(link_a.mapped_via_alias == 1 && target.mapped_via_alias == 1);
    graph_find(&graph_root, 0x400, NULL, 0);
    graph_find(&graph_root, 0x500, &target, 0x18);
    memory_region_set_alias_offset(&link_b, 0x10);
    graph_find(&graph_root, 0x500, &target, 0x20);
    FlatView *unchanged = address_space_to_flatview(&graph_space);
    memory_region_transaction_begin();
    memory_region_set_address(&link_b, 0x500);
    memory_region_set_alias_offset(&link_b, 0x10);
    memory_region_set_enabled(&link_b, true);
    memory_region_set_size(&link_b, 0x40);
    memory_region_set_unmergeable(&link_b, false);
    memory_region_transaction_commit();
    CHECK(address_space_to_flatview(&graph_space) == unchanged);
    memory_region_del_subregion(&graph_root, &link_b);
    CHECK(link_a.mapped_via_alias == 0 && target.mapped_via_alias == 0);
    CHECK(!memory_region_is_mapped(&target));
    memory_region_set_address(&link_b, 0x700);
    CHECK(link_b.addr == 0x700 && !link_b.container);
    memory_region_add_subregion(&graph_root, 0x600, &link_a);
    CHECK(target.mapped_via_alias == 1);
    memory_region_del_subregion(&graph_root, &link_a);
    CHECK(target.mapped_via_alias == 0);
    memory_region_set_size(&target, UINT64_MAX);
    CHECK(int128_eq(target.size, int128_2_64()));
    memory_region_set_size(&target, 0);
    CHECK(!int128_nz(target.size));
    memory_region_set_enabled(&graph_root, false);
    unchanged = address_space_to_flatview(&graph_space);
    memory_region_del_subregion(&graph_root, &leaf_c);
    memory_region_add_subregion_overlap(&graph_root, 0x100, &leaf_c, 10);
    CHECK(address_space_to_flatview(&graph_space) == unchanged);
    memory_region_set_enabled(&leaf_c, true);
    memory_region_set_enabled(&graph_root, true);
    graph_find(&graph_root, 0x100, &leaf_c, 0);
    address_space_destroy(&graph_space);
    fprintf(stdout, "memory graph: priority=1 tieMove=1 aliases=2 counts=1 noop=1 sizes=2 disabled=1\n");
}

typedef struct RegionOwner { Object parent; MemoryRegion leaf; AddressSpace spaces[2]; } RegionOwner;
static int region_owner_finalized, region_destructed;
static void region_owner_finalize(Object *object) { qatomic_inc(&region_owner_finalized); }
static void region_destruct(MemoryRegion *region) { qatomic_inc(&region_destructed); }
static RegionOwner *region_owner_new(void)
{
    RegionOwner *owner = (RegionOwner *)object_new("lqemu-contract-region-owner");
    memory_region_init_io(&owner->leaf, OBJECT(owner), &io, (void *)24, "owned-region", 0x100);
    owner->leaf.destructor = region_destruct;
    memory_region_add_coalescing(&owner->leaf, 0x10, 4);
    return owner;
}
static void region_state_contracts(void)
{
    static const TypeInfo owner_type = { .name = "lqemu-contract-region-owner", .parent = TYPE_OBJECT,
        .instance_size = sizeof(RegionOwner), .instance_finalize = region_owner_finalize };
    static MemoryRegion state_root, permanent;
    static AddressSpace state_space;
    type_register_static(&owner_type);
    memory_region_ref(NULL); memory_region_unref(NULL);
    RegionOwner *owner = region_owner_new();
    CHECK(memory_region_owner(&owner->leaf) == OBJECT(owner));
    CHECK(!strcmp(memory_region_name(&owner->leaf), "owned-region"));
    CHECK(memory_region_size(&owner->leaf) == 0x100);
    CHECK(!memory_region_is_ram_device(&owner->leaf) && !memory_region_is_protected(&owner->leaf));
    CHECK(!memory_region_has_guest_memfd(&owner->leaf));
    uint32_t references = OBJECT(owner)->ref;
    memory_region_ref(&owner->leaf);
    CHECK(OBJECT(owner)->ref == references + 1);
    memory_region_unref(&owner->leaf);
    CHECK(OBJECT(owner)->ref == references);
    MemoryRegionSection source = { .mr = &owner->leaf };
    MemoryRegionSection *copy = memory_region_section_new_copy(&source);
    object_unref(OBJECT(owner));
    CHECK(qatomic_read(&region_owner_finalized) == 0 && qatomic_read(&region_destructed) == 0);
    memory_region_section_free_copy(copy);
    CHECK(qatomic_read(&region_owner_finalized) == 1 && qatomic_read(&region_destructed) == 1);
    memory_region_init_io(&permanent, NULL, &io, (void *)25, "permanent-region", 0x100);
    references = OBJECT(&permanent)->ref;
    memory_region_ref(&permanent); memory_region_unref(&permanent);
    CHECK(OBJECT(&permanent)->ref == references);
    memory_region_init(&state_root, NULL, "region-state-root", 0x1000);
    address_space_init(&state_space, &state_root, "region-state-space");
    owner = region_owner_new();
    memory_region_add_subregion(&state_root, 0x100, &owner->leaf);
    FlatView *unchanged = address_space_to_flatview(&state_space);
    memory_region_set_readonly(&owner->leaf, false);
    memory_region_set_nonvolatile(&owner->leaf, false);
    memory_region_rom_device_set_romd(&owner->leaf, owner->leaf.romd_mode);
    CHECK(address_space_to_flatview(&state_space) == unchanged);
    memory_region_transaction_begin();
    memory_region_set_readonly(&owner->leaf, true);
    memory_region_set_nonvolatile(&owner->leaf, true);
    memory_region_transaction_commit();
    CHECK(address_space_to_flatview(&state_space) != unchanged);
    source = memory_region_find(&state_root, 0x110, 4);
    CHECK(source.mr == &owner->leaf && source.readonly && source.nonvolatile);
    copy = memory_region_section_new_copy(&source);
    memory_region_unref(source.mr);
    memory_region_del_subregion(&state_root, &owner->leaf);
    object_unref(OBJECT(owner));
    drain_call_rcu();
    CHECK(qatomic_read(&region_owner_finalized) == 1 && qatomic_read(&region_destructed) == 1);
    hwaddr offset = 0x110, length = 4;
    CHECK(flatview_translate(copy->fv, offset, &offset, &length, false, MEMTXATTRS_UNSPECIFIED) == copy->mr && offset == 0x10);
    CHECK(copy->readonly && copy->nonvolatile && memory_region_owner(copy->mr));
    memory_region_section_free_copy(copy);
    drain_call_rcu();
    CHECK(qatomic_read(&region_owner_finalized) == 2 && qatomic_read(&region_destructed) == 2);
    address_space_destroy(&state_space);
    fprintf(stdout, "memory region state: owned=2 finalized=2 deferred=1 attributes=1 permanent=1\n");
}

static void region_init_contracts(void)
{
    static MemoryRegion init_root, first, second, escaped, nameless, empty_name, unicode_name;
    static const TypeInfo owner_type = { .name = "lqemu-contract-init-owner", .parent = TYPE_OBJECT,
        .instance_size = sizeof(Object) };
    type_register_static(&owner_type);
    Object *owner = object_new(owner_type.name);
    object_property_add_child(object_get_root(), "lqemu-region-init-contract", owner);
    memory_region_init(&init_root, owner, "container", UINT64_MAX);
    memory_region_init_io(&first, owner, &io, (void *)26, "plain", 0x100);
    memory_region_init_io(&second, owner, &io, (void *)27, "plain", 0x200);
    memory_region_init(&escaped, owner, "x/y[z]\\q", 0);
    memory_region_init(&empty_name, owner, "", 0);
    memory_region_init(&unicode_name, owner, "ação", 0x10);
    memory_region_init(&nameless, owner, NULL, 0x40);
    CHECK(nameless.enabled && nameless.romd_mode && !nameless.readonly && !nameless.nonvolatile);
    CHECK(nameless.ops && nameless.destructor && QTAILQ_EMPTY(&nameless.subregions) && QTAILQ_EMPTY(&nameless.coalesced));
    CHECK(nameless.owner == owner && !OBJECT(&nameless)->parent && !nameless.name);
    CHECK(!strcmp(object_get_canonical_path_component(OBJECT(&first)), "plain[0]"));
    CHECK(!strcmp(object_get_canonical_path_component(OBJECT(&second)), "plain[1]"));
    CHECK(!strcmp(object_get_canonical_path_component(OBJECT(&escaped)), "x\\x2fy\\x5bz\\x5d\\x5cq[0]"));
    CHECK(!strcmp(memory_region_name(&escaped), "x/y[z]\\q"));
    CHECK(!strcmp(object_get_canonical_path_component(OBJECT(&empty_name)), "[0]"));
    CHECK(!strcmp(memory_region_name(&unicode_name), "ação"));
    CHECK(!strcmp(object_get_canonical_path_component(OBJECT(&unicode_name)), "ação[0]"));
    object_property_add_child(owner, "manual", OBJECT(&nameless));
    object_unref(OBJECT(&nameless));
    CHECK(!strcmp(memory_region_name(&nameless), "manual"));
    CHECK(memory_region_owner(&nameless) == owner);
    CHECK(object_property_get_uint(OBJECT(&init_root), "size", &error_abort) == UINT64_MAX);
    CHECK(int128_eq(init_root.size, int128_2_64()));
    char *path = object_property_get_str(OBJECT(&first), "container", &error_abort);
    CHECK(!strcmp(path, ""));
    g_free(path);
    memory_region_add_subregion_overlap(&init_root, 0x80, &first, -7);
    CHECK(object_property_get_link(OBJECT(&first), "container", &error_abort) == OBJECT(&init_root));
    path = object_property_get_str(OBJECT(&first), "container", &error_abort);
    char *expected = object_get_canonical_path(OBJECT(&init_root));
    CHECK(!strcmp(path, expected));
    g_free(path); g_free(expected);
    CHECK(object_property_get_uint(OBJECT(&first), "addr", &error_abort) == 0x80);
    CHECK(object_property_get_int(OBJECT(&first), "priority", &error_abort) == -7);
    CHECK(object_property_get_uint(OBJECT(&first), "size", &error_abort) == 0x100);
    const char *properties[] = { "addr", "priority", "size" };
    for (unsigned index = 0; index < G_N_ELEMENTS(properties); index++) {
        Error *error = NULL;
        CHECK(!object_property_set_int(OBJECT(&first), properties[index], 1, &error));
        CHECK(error != NULL);
        error_free(error);
    }
    CHECK(first.addr == 0x80 && first.priority == -7 && memory_region_size(&first) == 0x100);
    memory_region_del_subregion(&init_root, &first);
    path = object_property_get_str(OBJECT(&first), "container", &error_abort);
    CHECK(!strcmp(path, ""));
    g_free(path);
    object_unparent(owner);
    object_unref(owner);
    fprintf(stdout, "memory region init: escape=1 duplicate=1 properties=4 readonly=3 defaults=1 lazy=1\n");
}

static bool builder_accepts(void *opaque, hwaddr address, unsigned size, bool write, MemTxAttrs attrs)
{ return true; }
static MemTxResult builder_read_attrs(void *opaque, hwaddr address, uint64_t *data, unsigned size, MemTxAttrs attrs)
{ *data = 0; return MEMTX_OK; }
static unsigned builder_resize_calls;
static void builder_resized(const char *name, uint64_t size, void *host)
{
    CHECK(name && size == 0x2000 && host);
    builder_resize_calls++;
}
static void region_builder_contracts(void)
{
    static MemoryRegion io_regions[10], regions[8], builder_root;
    static MemoryRegionOps operations[9];
    static AddressSpace builder_space;
    Object *owner = object_new("lqemu-contract-init-owner");
    object_property_add_child(object_get_root(), "lqemu-region-builder-contract", owner);
    for (unsigned index = 0; index < 9; index++) { operations[index] = io; }
    operations[1].valid.min_access_size = 2; operations[1].valid.max_access_size = 4;
    operations[1].impl.max_access_size = 2;
    operations[2].impl.min_access_size = 4;
    operations[3].endianness = DEVICE_BIG_ENDIAN;
    operations[4].read_with_attrs = builder_read_attrs;
    operations[5].valid.accepts = builder_accepts;
    operations[6].read = NULL; operations[7].write = NULL;
    operations[8].valid.min_access_size = operations[8].valid.max_access_size = 0;
    operations[8].impl.min_access_size = operations[8].impl.max_access_size = 0;
    const unsigned masks[] = { 7, 2, 4, 0, 0, 0, 0, 0, 7, 0 };
    for (unsigned index = 0; index < 10; index++) {
        memory_region_init_io(&io_regions[index], owner, index == 9 ? NULL : &operations[index],
            (void *)28, "builder-io", 0x100);
        CHECK(io_regions[index].plain_io_sizes == masks[index]);
        CHECK(io_regions[index].plain_io32 == !!(masks[index] & 4));
        CHECK(io_regions[index].terminates && io_regions[index].opaque == (void *)28 && !io_regions[index].ram);
    }
    uint8_t *external = qemu_memalign(4096, 4096), *device = qemu_memalign(4096, 4096);
    memset(external, 0x5a, 4096); memset(device, 0x6b, 4096);
    CHECK(memory_region_init_ram_nomigrate(&regions[0], owner, "builder-ram", 0x1000, &error_abort));
    CHECK(memory_region_init_ram_flags_nomigrate(&regions[1], owner, "builder-flags", 0x1000, 0, &error_abort));
    memory_region_init_ram_ptr(&regions[2], owner, "builder-pointer", 0x1000, external);
    memory_region_init_ram_device_ptr(&regions[3], owner, "builder-device", 0x1000, device);
    CHECK(memory_region_init_rom_nomigrate(&regions[4], owner, "builder-rom", 0x1000, &error_abort));
    CHECK(memory_region_init_rom_device_nomigrate(&regions[5], owner, &io, (void *)9, "builder-rom-device", 0x1000, &error_abort));
    memory_region_init_alias(&regions[6], owner, "builder-alias", &regions[2], 0x100, 0x100);
    CHECK(memory_region_init_resizeable_ram(&regions[7], owner, "builder-resize", 0x1000, 0x2000, builder_resized, &error_abort));
    CHECK(regions[0].ram && regions[1].ram && regions[2].ram && regions[3].ram);
    CHECK(regions[3].ram_device && regions[3].opaque == &regions[3]);
    CHECK(regions[4].ram && regions[4].readonly && !regions[4].rom_device);
    CHECK(regions[5].rom_device && !regions[5].ram && regions[5].romd_mode);
    CHECK(regions[6].alias == &regions[2] && regions[6].alias_offset == 0x100 && !regions[6].terminates);
    CHECK(memory_region_get_ram_ptr(&regions[2]) == external);
    CHECK(memory_region_get_ram_ptr(&regions[3]) == device);
    CHECK(memory_region_get_ram_ptr(&regions[6]) == external + 0x100);
    memory_region_ram_resize(&regions[7], 0x2000, &error_abort);
    CHECK(builder_resize_calls == 1 && memory_region_size(&regions[7]) == 0x2000);
    memset(memory_region_get_ram_ptr(&regions[4]), 0x3c, 0x1000);
    memset(memory_region_get_ram_ptr(&regions[5]), 0x4d, 0x1000);
    memory_region_init(&builder_root, NULL, "builder-root", 0x10000);
    const hwaddr addresses[] = { 0x1000, 0x2000, 0x3000, 0x4000, 0x5000, 0x6000, 0x8000, 0xa000 };
    for (unsigned index = 0; index < 8; index++) { memory_region_add_subregion(&builder_root, addresses[index], &regions[index]); }
    address_space_init(&builder_space, &builder_root, "builder-space");
    uint32_t value = 0x11223344, result = 0;
    CHECK(address_space_write(&builder_space, 0x1000, MEMTXATTRS_UNSPECIFIED, &value, 4) == MEMTX_OK);
    CHECK(address_space_read(&builder_space, 0x1000, MEMTXATTRS_UNSPECIFIED, &result, 4) == MEMTX_OK && result == value);
    CHECK(address_space_write(&builder_space, 0x8000, MEMTXATTRS_UNSPECIFIED, &value, 4) == MEMTX_OK);
    CHECK(!memcmp(external + 0x100, &value, 4));
    CHECK(address_space_write(&builder_space, 0x4000, MEMTXATTRS_UNSPECIFIED, &value, 4) == MEMTX_OK);
    CHECK(!memcmp(device, &value, 4));
    CHECK(address_space_write(&builder_space, 0x5000, MEMTXATTRS_UNSPECIFIED, &value, 4) != MEMTX_OK);
    CHECK(address_space_read(&builder_space, 0x5000, MEMTXATTRS_UNSPECIFIED, &result, 4) == MEMTX_OK && result == 0x3c3c3c3c);
    CHECK(address_space_read(&builder_space, 0x6000, MEMTXATTRS_UNSPECIFIED, &result, 4) == MEMTX_OK && result == 0x4d4d4d4d);
    memory_region_rom_device_set_romd(&regions[5], false);
    CHECK(address_space_read(&builder_space, 0x6000, MEMTXATTRS_UNSPECIFIED, &result, 4) == MEMTX_OK && result == 0x09090909);
    for (unsigned index = 0; index < 8; index++) { memory_region_del_subregion(&builder_root, &regions[index]); }
    address_space_destroy(&builder_space);
    drain_call_rcu();
    object_unparent(owner); object_unref(owner);
    drain_call_rcu();
    CHECK(!memcmp(external + 0x100, &value, 4) && !memcmp(device, &value, 4));
    qemu_vfree(external); qemu_vfree(device);
    fprintf(stdout, "memory region builders: ioMasks=10 ram=4 rom=2 alias=1 resize=1 external=2\n");
}

static void address_space_contracts(void)
{
    static MemoryRegion trigger;
    bool upstream = !g_strcmp0(g_getenv("LQEMU_TEST_UPSTREAM_MEMORY"), "1");
    memory_region_init(&trigger, NULL, "address-space-cache-trigger", 1);
    unsigned initial = qatomic_read(&region_owner_finalized);
    CHECK(qatomic_read(&region_destructed) == initial);
    for (unsigned cycle = 0; cycle < 4; cycle++) {
        RegionOwner *owner = region_owner_new();
        AddressSpace *spaces = owner->spaces;
        address_space_init(&spaces[0], &owner->leaf, NULL);
        address_space_init(&spaces[1], &owner->leaf, "address-space-second");
        CHECK(!strcmp(spaces[0].name, "anonymous") && !strcmp(spaces[1].name, "address-space-second"));
        CHECK(spaces[0].max_bounce_buffer_size == DEFAULT_MAX_BOUNCE_BUFFER_SIZE && spaces[0].bounce_buffer_size == 0);
        CHECK(spaces[0].ioeventfd_notifiers == 0 && QTAILQ_EMPTY(&spaces[0].listeners) && QLIST_EMPTY(&spaces[0].map_client_list));
        FlatView *held = address_space_get_flatview(&spaces[0]);
        CHECK(held == address_space_to_flatview(&spaces[1]));
        object_unref(OBJECT(owner));
        address_space_destroy(&spaces[0]);
        drain_call_rcu(); drain_call_rcu();
        CHECK(qatomic_read(&region_owner_finalized) == initial + cycle);
        CHECK(address_space_to_flatview(&spaces[1]) == held);
        hwaddr offset = 0x10, length = 4;
        CHECK(flatview_translate(held, offset, &offset, &length, false, MEMTXATTRS_UNSPECIFIED) == &owner->leaf && offset == 0x10);
        address_space_destroy(&spaces[1]);
        drain_call_rcu(); drain_call_rcu();
        CHECK(qatomic_read(&region_owner_finalized) == initial + cycle);
        flatview_unref(held);
        drain_call_rcu(); drain_call_rcu();
        CHECK(qatomic_read(&region_owner_finalized) == initial + cycle + (upstream ? 0 : 1));
        CHECK(qatomic_read(&region_destructed) == initial + cycle + (upstream ? 0 : 1));
        /* Demonstrate the old retention explicitly, then release its stale
         * cache entry through an unrelated topology change for clean teardown. */
        memory_region_set_enabled(&trigger, !trigger.enabled);
        drain_call_rcu(); drain_call_rcu();
        CHECK(qatomic_read(&region_owner_finalized) == initial + cycle + 1);
        CHECK(qatomic_read(&region_destructed) == initial + cycle + 1);
    }
    RegionOwner *owner = region_owner_new();
    memory_region_set_enabled(&owner->leaf, false);
    address_space_init(&owner->spaces[0], &owner->leaf, "address-space-empty-owned");
    CHECK(address_space_to_flatview(&owner->spaces[0])->nr == 0);
    AddressSpace *empty = &owner->spaces[0];
    object_unref(OBJECT(owner));
    address_space_destroy(empty);
    drain_call_rcu(); drain_call_rcu();
    CHECK(qatomic_read(&region_owner_finalized) == initial + 5 && qatomic_read(&region_destructed) == initial + 5);
    fprintf(stdout, "memory address space: cycles=4 shared=1 retained=1 embedded=1 emptyOwner=1 cache=%s\n", upstream ? "legacy-retention" : "released");
}

typedef struct AccessPolicyState {
    unsigned calls, reads, writes, size;
    bool allow, writing;
    hwaddr address;
    MemTxAttrs attrs;
    MemoryRegion *region;
    const MemoryRegionOps *replacement;
} AccessPolicyState;
static bool access_policy_accepts(void *opaque, hwaddr address, unsigned size, bool writing, MemTxAttrs attrs)
{
    AccessPolicyState *state = opaque;
    state->calls++; state->address = address; state->size = size; state->writing = writing; state->attrs = attrs;
    if (state->replacement) { state->region->ops = state->replacement; state->replacement = NULL; }
    return state->allow;
}
static uint64_t access_policy_read(void *opaque, hwaddr address, unsigned size)
{ AccessPolicyState *state = opaque; state->reads++; return 0; }
static void access_policy_write(void *opaque, hwaddr address, uint64_t value, unsigned size)
{ AccessPolicyState *state = opaque; state->writes++; }
static void access_policy_contracts(void)
{
    static MemoryRegion policy_region, unassigned, device_region;
    static MemoryRegionOps policy_ops;
    AccessPolicyState state = { 0 };
    Object *owner = object_new("lqemu-contract-init-owner");
    object_property_add_child(object_get_root(), "lqemu-access-policy-contract", owner);
    policy_ops = (MemoryRegionOps) { .read = access_policy_read, .write = access_policy_write,
        .endianness = DEVICE_LITTLE_ENDIAN };
    memory_region_init_io(&policy_region, owner, &policy_ops, &state, "access-policy", 0x100);
    typedef struct PolicyCase { unsigned minimum, maximum, address, size; bool unaligned, callback, allow, expected; } PolicyCase;
    static const PolicyCase cases[] = {
        {0,0,1,1,false,true,true,true}, {0,0,1,2,false,true,true,false},
        {0,0,2,2,false,true,true,true}, {0,0,2,4,false,true,true,false},
        {0,0,4,4,false,true,true,true}, {0,0,4,8,false,true,true,false},
        {0,0,8,8,false,true,true,true}, {4,0,2,2,false,true,true,true},
        {2,4,0,1,false,true,true,false}, {2,4,0,2,false,true,true,true},
        {2,4,0,4,false,true,true,true}, {2,4,0,8,false,true,true,false},
        {2,4,1,2,true,true,true,true}, {2,4,3,4,true,true,true,true},
        {8,4,0,4,false,true,true,false}, {8,4,0,8,false,true,true,false},
        {1,8,0,4,false,true,false,false}, {1,8,1,8,false,true,false,false},
        {1,8,0,4,false,false,false,true}, {1,8,1,8,false,false,false,false},
    };
    for (unsigned index = 0; index < G_N_ELEMENTS(cases); index++) {
        const PolicyCase *test = &cases[index];
        policy_ops.valid.min_access_size = test->minimum;
        policy_ops.valid.max_access_size = test->maximum;
        policy_ops.valid.unaligned = test->unaligned;
        policy_ops.valid.accepts = test->callback ? access_policy_accepts : NULL;
        for (unsigned writing = 0; writing < 2; writing++) {
            for (unsigned secure = 0; secure < 2; secure++) {
                state.calls = 0; state.allow = test->allow;
                MemTxAttrs attrs = { .secure = secure, .user = writing, .requester_id = 0x3344, .pid = 0x7a, .space = 2 };
                CHECK(memory_region_access_valid(&policy_region, test->address, test->size, writing, attrs) == test->expected);
                CHECK(state.calls == (test->callback ? 1 : 0));
                CHECK(!test->callback || (state.address == test->address && state.size == test->size && state.writing == writing &&
                    state.attrs.secure == secure && state.attrs.user == writing && state.attrs.requester_id == 0x3344 &&
                    state.attrs.pid == 0x7a && state.attrs.space == 2 && !state.attrs.unspecified && !state.attrs.memory));
            }
        }
    }
    MemoryRegionOps replacement = policy_ops;
    replacement.valid.min_access_size = 1; replacement.valid.max_access_size = 1;
    replacement.valid.unaligned = true;
    policy_ops.valid.accepts = access_policy_accepts;
    policy_ops.valid.min_access_size = 1; policy_ops.valid.max_access_size = 8;
    state.allow = true; state.calls = 0; state.region = &policy_region; state.replacement = &replacement;
    CHECK(!memory_region_access_valid(&policy_region, 0, 4, false, MEMTXATTRS_UNSPECIFIED));
    CHECK(policy_region.ops == &replacement && state.calls == 1);
    policy_region.ops = &policy_ops;
    state.allow = false; state.calls = 0;
    uint64_t value = UINT64_MAX;
    CHECK(memory_region_dispatch_read(&policy_region, 3, &value, MO_32, MEMTXATTRS_UNSPECIFIED) == MEMTX_DECODE_ERROR && value == 0);
    CHECK(memory_region_dispatch_write(&policy_region, 3, 0x1234, MO_32, MEMTXATTRS_UNSPECIFIED) == MEMTX_DECODE_ERROR);
    CHECK(state.calls == 2 && state.reads == 0 && state.writes == 0);
    memory_region_init_io(&unassigned, owner, NULL, NULL, "access-unassigned", 0x100);
    value = UINT64_MAX;
    CHECK(memory_region_dispatch_read(&unassigned, 0, &value, MO_32, MEMTXATTRS_UNSPECIFIED) == MEMTX_DECODE_ERROR && value == 0);
    CHECK(memory_region_dispatch_write(&unassigned, 0, 0x1234, MO_32, MEMTXATTRS_UNSPECIFIED) == MEMTX_DECODE_ERROR);
    uint8_t *backing = qemu_memalign(4096, 4096);
    memory_region_init_ram_device_ptr(&device_region, owner, "access-ram-device", 4096, backing);
    for (unsigned size = 1; size <= 8; size *= 2) {
        for (unsigned offset = 0; offset < 8; offset++) {
            uint8_t expected[32];
            memset(backing, 0xa5, 32); memset(expected, 0xa5, sizeof(expected));
            value = UINT64_C(0xfedcba9876543210);
            for (unsigned byte = 0; byte < size; byte++) { expected[offset + byte] = value >> (byte * 8); }
            CHECK(memory_region_dispatch_write(&device_region, offset, value, size_memop(size) | MO_LE, MEMTXATTRS_UNSPECIFIED) == MEMTX_OK);
            CHECK(!memcmp(backing, expected, sizeof(expected)));
            uint64_t result = 0, mask = size == 8 ? UINT64_MAX : (UINT64_C(1) << (size * 8)) - 1;
            CHECK(memory_region_dispatch_read(&device_region, offset, &result, size_memop(size) | MO_LE, MEMTXATTRS_UNSPECIFIED) == MEMTX_OK && result == (value & mask));
        }
    }
    object_unparent(owner); object_unref(owner);
    drain_call_rcu(); drain_call_rcu();
    qemu_vfree(backing);
    fprintf(stdout, "memory access policy: cases=20 attrs=4 reconfig=1 rejects=2 unassigned=2 ramWidths=4 unaligned=8\n");
}

typedef struct DispatchRecord { hwaddr address; unsigned size; MemTxAttrs attrs; } DispatchRecord;
typedef struct DispatchState { uint8_t bytes[32]; bool big; unsigned count; DispatchRecord records[8]; } DispatchState;
static void dispatch_record(DispatchState *state, hwaddr address, unsigned size, MemTxAttrs attrs)
{
    g_assert(state->count < 8 && address + size <= sizeof(state->bytes));
    state->records[state->count++] = (DispatchRecord) { address, size, attrs };
}
static uint64_t dispatch_read_part(DispatchState *state, hwaddr address, unsigned size, MemTxAttrs attrs)
{
    dispatch_record(state, address, size, attrs);
    uint64_t value = 0;
    for (unsigned index = 0; index < size; index++) {
        value = state->big ? (value << 8) | state->bytes[address + index] :
            value | (uint64_t)state->bytes[address + index] << (index * 8);
    }
    return value;
}
static void dispatch_write_part(DispatchState *state, hwaddr address, uint64_t value, unsigned size, MemTxAttrs attrs)
{
    dispatch_record(state, address, size, attrs);
    for (unsigned index = 0; index < size; index++) {
        unsigned shift = (state->big ? size - 1 - index : index) * 8;
        state->bytes[address + index] = value >> shift;
    }
}
static uint64_t dispatch_plain_read(void *opaque, hwaddr address, unsigned size)
{ return dispatch_read_part(opaque, address, size, MEMTXATTRS_UNSPECIFIED); }
static void dispatch_plain_write(void *opaque, hwaddr address, uint64_t value, unsigned size)
{ dispatch_write_part(opaque, address, value, size, MEMTXATTRS_UNSPECIFIED); }
static MemTxResult dispatch_status(unsigned index)
{ return index == 0 ? MEMTX_ERROR : index == 1 ? MEMTX_DECODE_ERROR : index == 2 ? MEMTX_ACCESS_ERROR : MEMTX_OK; }
static MemTxResult dispatch_attrs_read(void *opaque, hwaddr address, uint64_t *value, unsigned size, MemTxAttrs attrs)
{
    DispatchState *state = opaque; unsigned index = state->count;
    *value = dispatch_read_part(state, address, size, attrs); return dispatch_status(index);
}
static MemTxResult dispatch_attrs_write(void *opaque, hwaddr address, uint64_t value, unsigned size, MemTxAttrs attrs)
{
    DispatchState *state = opaque; unsigned index = state->count;
    dispatch_write_part(state, address, value, size, attrs); return dispatch_status(index);
}
static void dispatch_verify(DispatchState *state, unsigned width, unsigned chunks, bool attrs)
{
    CHECK(state->count == chunks);
    for (unsigned index = 0; index < chunks; index++) {
        CHECK(state->records[index].address == 3 + index * width && state->records[index].size == width);
        CHECK(!attrs || (state->records[index].attrs.secure && state->records[index].attrs.user &&
            state->records[index].attrs.requester_id == 0x4455 && state->records[index].attrs.pid == 0x21));
    }
}
static void dispatch_value_contracts(void)
{
    static MemoryRegion region, alias_a, alias_b;
    static MemoryRegionOps ops;
    DispatchState state = { 0 };
    Object *owner = object_new("lqemu-contract-init-owner");
    object_property_add_child(object_get_root(), "lqemu-dispatch-value-contract", owner);
    ops = (MemoryRegionOps) { .valid = { .min_access_size = 1, .max_access_size = 8, .unaligned = true } };
    memory_region_init_io(&region, owner, &ops, &state, "dispatch-value", 32);
    MemTxAttrs attrs = { .secure = true, .user = true, .requester_id = 0x4455, .pid = 0x21 };
    for (unsigned size = 1; size <= 8; size *= 2) {
        for (unsigned maximum = 1; maximum <= 8; maximum *= 2) {
            for (unsigned device_big = 0; device_big < 2; device_big++) {
                for (unsigned operation_big = 0; operation_big < 2; operation_big++) {
                    for (unsigned attributed = 0; attributed < 2; attributed++) {
                        ops.endianness = device_big ? DEVICE_BIG_ENDIAN : DEVICE_LITTLE_ENDIAN;
                        ops.impl.min_access_size = 1; ops.impl.max_access_size = maximum;
                        ops.read = attributed ? NULL : dispatch_plain_read;
                        ops.write = attributed ? NULL : dispatch_plain_write;
                        ops.read_with_attrs = attributed ? dispatch_attrs_read : NULL;
                        ops.write_with_attrs = attributed ? dispatch_attrs_write : NULL;
                        state.big = device_big; state.count = 0;
                        for (unsigned byte = 0; byte < 32; byte++) { state.bytes[byte] = 0x10 + byte; }
                        uint64_t expected = 0;
                        for (unsigned byte = 0; byte < size; byte++) {
                            unsigned shift = (operation_big ? size - 1 - byte : byte) * 8;
                            expected |= (uint64_t)state.bytes[3 + byte] << shift;
                        }
                        unsigned width = MIN(size, maximum), chunks = size / width;
                        MemTxResult status = attributed ? (chunks >= 3 ? 7 : chunks == 2 ? 3 : 1) : MEMTX_OK;
                        MemOp operation = size_memop(size) | (operation_big ? MO_BE : MO_LE);
                        uint64_t value = UINT64_MAX;
                        CHECK(memory_region_dispatch_read(&region, 3, &value, operation, attrs) == status && value == expected);
                        dispatch_verify(&state, width, chunks, attributed);
                        uint64_t mask = size == 8 ? UINT64_MAX : (UINT64_C(1) << (size * 8)) - 1;
                        value = UINT64_C(0xfedcba9876543210) & mask;
                        uint8_t bytes[32]; memset(bytes, 0xa5, sizeof(bytes)); memset(state.bytes, 0xa5, sizeof(state.bytes));
                        for (unsigned byte = 0; byte < size; byte++) {
                            unsigned shift = (operation_big ? size - 1 - byte : byte) * 8;
                            bytes[3 + byte] = value >> shift;
                        }
                        state.count = 0;
                        CHECK(memory_region_dispatch_write(&region, 3, value, operation, attrs) == status);
                        CHECK(!memcmp(state.bytes, bytes, sizeof(bytes)));
                        dispatch_verify(&state, width, chunks, attributed);
                    }
                }
            }
        }
    }
    ops.read = dispatch_plain_read; ops.write = dispatch_plain_write;
    ops.read_with_attrs = NULL; ops.write_with_attrs = NULL;
    ops.impl.min_access_size = ops.impl.max_access_size = 4;
    for (unsigned big = 0; big < 2; big++) {
        ops.endianness = big ? DEVICE_BIG_ENDIAN : DEVICE_LITTLE_ENDIAN; state.big = big;
        state.count = 0;
        for (unsigned byte = 0; byte < 32; byte++) { state.bytes[byte] = 0x10 + byte; }
        uint64_t value = 0;
        CHECK(memory_region_dispatch_read(&region, 0, &value, MO_8, attrs) == MEMTX_OK);
        CHECK(value == (big ? 0x10 : 0x13121110));
        CHECK(state.count == 1 && state.records[0].size == 4);
        state.count = 0;
        CHECK(memory_region_dispatch_write(&region, 0, 0xab, MO_8, attrs) == MEMTX_OK);
        CHECK(state.bytes[0] == 0xab && state.bytes[1] == 0 && state.bytes[2] == 0 && state.bytes[3] == 0);
    }
    ops.impl.min_access_size = 1; ops.impl.max_access_size = 8;
    ops.endianness = DEVICE_LITTLE_ENDIAN; state.big = false; state.count = 0;
    memory_region_init_alias(&alias_a, owner, "dispatch-alias-a", &region, 2, 16);
    memory_region_init_alias(&alias_b, owner, "dispatch-alias-b", &alias_a, 1, 8);
    uint32_t epoch = qatomic_read(&memory_region_device_epoch); uint64_t value = 0;
    CHECK(memory_region_dispatch_read(&alias_b, 0, &value, MO_16 | MO_LE, attrs) == MEMTX_OK);
    CHECK(state.count == 1 && state.records[0].address == 3 && qatomic_read(&memory_region_device_epoch) - epoch == 3);
    object_unparent(owner); object_unref(owner);
    fprintf(stdout, "memory dispatch values: matrix=128 widen=2 aliases=2 attrs=1 errors=1\n");
}

typedef struct GuardState { MemoryRegion *region, *target; unsigned mode, calls; MemTxResult nested; } GuardState;
static jmp_buf dispatch_guard_jump;
static uint64_t dispatch_guard_read(void *opaque, hwaddr address, unsigned size)
{
    GuardState *state = opaque; state->calls++;
    if (state->mode == 3) { longjmp(dispatch_guard_jump, 1); }
    if (state->mode) {
        unsigned saved = state->mode; state->mode = 0;
        uint64_t value = 0;
        state->nested = memory_region_dispatch_read(saved == 1 ? state->region : state->target,
            0, &value, MO_8, MEMTXATTRS_UNSPECIFIED);
        state->mode = saved;
    }
    return 0x55;
}
static void dispatch_guard_contracts(void)
{
    static const TypeInfo device_type = { .name = "lqemu-dispatch-guard-device", .parent = TYPE_DEVICE,
        .instance_size = sizeof(DeviceState) };
    static const MemoryRegionOps ops = { .read = dispatch_guard_read, .write = write_tag,
        .endianness = DEVICE_LITTLE_ENDIAN, .valid = { .min_access_size = 1, .max_access_size = 8 },
        .impl = { .min_access_size = 1, .max_access_size = 8 } };
    static MemoryRegion regions[2];
    static GuardState states[2];
    type_register_static(&device_type);
    DeviceState *devices[2] = { qdev_new(device_type.name), qdev_new(device_type.name) };
    for (unsigned index = 0; index < 2; index++) {
        states[index].region = &regions[index]; states[index].target = &regions[1 - index];
        memory_region_init_io(&regions[index], OBJECT(devices[index]), &ops, &states[index], "guard-region", 8);
    }
    uint64_t value = 0;
    states[0].mode = 1;
    CHECK(memory_region_dispatch_read(&regions[0], 0, &value, MO_8, MEMTXATTRS_UNSPECIFIED) == MEMTX_OK && value == 0x55);
    CHECK(states[0].nested == MEMTX_ACCESS_ERROR && states[0].calls == 1 && !devices[0]->mem_reentrancy_guard.engaged_in_io);
    regions[0].disable_reentrancy_guard = true; states[0].calls = 0;
    CHECK(memory_region_dispatch_read(&regions[0], 0, &value, MO_8, MEMTXATTRS_UNSPECIFIED) == MEMTX_OK);
    CHECK(states[0].nested == MEMTX_OK && states[0].calls == 2);
    regions[0].disable_reentrancy_guard = false; memory_region_set_readonly(&regions[0], true); states[0].calls = 0;
    CHECK(memory_region_dispatch_read(&regions[0], 0, &value, MO_8, MEMTXATTRS_UNSPECIFIED) == MEMTX_OK);
    CHECK(states[0].nested == MEMTX_OK && states[0].calls == 2);
    memory_region_set_readonly(&regions[0], false);
    states[0].mode = states[1].mode = 2; states[0].calls = states[1].calls = 0;
    CHECK(memory_region_dispatch_read(&regions[0], 0, &value, MO_8, MEMTXATTRS_UNSPECIFIED) == MEMTX_OK);
    CHECK(states[0].nested == MEMTX_OK && states[1].nested == MEMTX_ACCESS_ERROR && states[0].calls == 1 && states[1].calls == 1);
    CHECK(!devices[0]->mem_reentrancy_guard.engaged_in_io && !devices[1]->mem_reentrancy_guard.engaged_in_io);
    states[1].mode = 3;
    if (!setjmp(dispatch_guard_jump)) {
        memory_region_dispatch_read(&regions[0], 0, &value, MO_8, MEMTXATTRS_UNSPECIFIED);
        CHECK(false);
    }
    CHECK(devices[0]->mem_reentrancy_guard.engaged_in_io && devices[1]->mem_reentrancy_guard.engaged_in_io);
    memory_region_accesses_abandoned();
    CHECK(!devices[0]->mem_reentrancy_guard.engaged_in_io && !devices[1]->mem_reentrancy_guard.engaged_in_io);
    memory_region_accesses_abandoned(); states[0].mode = states[1].mode = 0;
    CHECK(memory_region_dispatch_read(&regions[0], 0, &value, MO_8, MEMTXATTRS_UNSPECIFIED) == MEMTX_OK);
    CHECK(!devices[0]->mem_reentrancy_guard.engaged_in_io);
    object_unref(OBJECT(devices[0])); object_unref(OBJECT(devices[1]));
    fprintf(stdout, "memory dispatch guards: self=1 bypass=2 crossDevice=1 abandon=2 recover=1\n");
}

int qemu_default_main(void)
{ int status = qemu_main_loop(); qemu_cleanup(status); return status; }
typedef struct DirtyObserver {
    MemoryListener listener;
    unsigned id;
} DirtyObserver;
typedef struct DirtyEvent {
    char kind;
    unsigned observer;
    MemoryRegion *region;
    hwaddr offset, address, length;
    bool final;
} DirtyEvent;
static DirtyEvent dirty_events[64];
static unsigned dirty_event_count, dirty_starts, dirty_stops;
static MemoryRegion *dirty_target;
static void dirty_record(MemoryListener *listener, char kind,
                          MemoryRegionSection *section, bool final)
{
    DirtyObserver *state = container_of(listener, DirtyObserver, listener);
    CHECK(dirty_event_count < G_N_ELEMENTS(dirty_events));
    DirtyEvent *event = &dirty_events[dirty_event_count++];
    *event = (DirtyEvent) { .kind = kind, .observer = state->id, .final = final };
    if (section) {
        CHECK(section->fv && section->mr && int128_nz(section->size));
        event->region = section->mr;
        event->offset = section->offset_within_region;
        event->address = section->offset_within_address_space;
        event->length = int128_get64(section->size);
    }
}
static void dirty_sync(MemoryListener *l, MemoryRegionSection *s) { dirty_record(l, 's', s, false); }
static void dirty_clear(MemoryListener *l, MemoryRegionSection *s) { dirty_record(l, 'c', s, false); }
static void dirty_global(MemoryListener *l, bool final) { dirty_record(l, 'g', NULL, final); }
static void dirty_after(MemoryListener *l) { dirty_record(l, 'a', NULL, false); }
static void dirty_start(MemoryListener *l, MemoryRegionSection *s, int old, int next)
{ if (s->mr == dirty_target && ((old ^ next) & BIT(DIRTY_MEMORY_VGA))) { dirty_starts++; } }
static void dirty_stop(MemoryListener *l, MemoryRegionSection *s, int old, int next)
{ if (s->mr == dirty_target && ((old ^ next) & BIT(DIRTY_MEMORY_VGA))) { dirty_stops++; } }
static void dirty_expect(unsigned index, char kind, unsigned observer,
                          MemoryRegion *region, hwaddr offset,
                          hwaddr address, hwaddr length, bool final)
{
    CHECK(index < dirty_event_count);
    DirtyEvent *event = &dirty_events[index];
    CHECK(event->kind == kind && event->observer == observer && event->final == final);
    CHECK(event->region == region && event->offset == offset &&
          event->address == address && event->length == length);
}
static void dirty_contracts(void)
{
    static MemoryRegion top, ram, peer, inactive, aliases[2];
    static AddressSpace as;
    static DirtyObserver observers[3];
    Error *error = NULL;
    memory_region_init(&top, NULL, "dirty-root", 0x40000);
    memory_region_init_ram_nomigrate(&ram, NULL, "dirty-ram", 0x10000, &error);
    CHECK(!error && ram.ram_block);
    memory_region_init_ram_nomigrate(&peer, NULL, "dirty-peer", 0x2000, &error);
    CHECK(!error && peer.ram_block);
    memory_region_init_io(&inactive, NULL, &io, NULL, "dirty-inactive", 0x1000);
    memory_region_init_alias(&aliases[0], NULL, "dirty-alias-0", &ram, 0x1000, 0x3000);
    memory_region_init_alias(&aliases[1], NULL, "dirty-alias-1", &ram, 0x6000, 0x2000);
    memory_region_add_subregion(&top, 0x2000, &aliases[0]);
    memory_region_add_subregion(&top, 0x10000, &aliases[1]);
    memory_region_add_subregion(&top, 0x20000, &peer);
    memory_region_add_subregion(&top, 0x30000, &inactive);
    address_space_init(&as, &top, "dirty-space");
    dirty_target = &ram;
    CHECK(memory_region_is_logging(&ram, DIRTY_MEMORY_CODE));
    CHECK(!memory_region_is_logging(&ram, DIRTY_MEMORY_VGA));
    CHECK(!memory_region_is_logging(&ram, DIRTY_MEMORY_MIGRATION));
    CHECK(memory_region_get_dirty_log_mask(&inactive) == 0);
    for (unsigned i = 0; i < 3; i++) {
        observers[i].id = i;
        observers[i].listener = (MemoryListener) {
            .name = "dirty-contract", .priority = 41 + i,
            .log_sync = i < 2 ? dirty_sync : NULL,
            .log_clear = i < 2 ? dirty_clear : NULL,
            .log_sync_global = i == 2 ? dirty_global : NULL,
            .log_global_after_sync = dirty_after,
            .log_start = dirty_start, .log_stop = dirty_stop,
        };
        memory_listener_register(&observers[i].listener, &as);
    }
    memory_region_set_log(&ram, true, DIRTY_MEMORY_VGA);
    CHECK(memory_region_is_logging(&ram, DIRTY_MEMORY_VGA));
    CHECK(dirty_starts == 6 && dirty_stops == 0);
    FlatView *held = address_space_get_flatview(&as);
    memory_region_set_log(&ram, true, DIRTY_MEMORY_VGA);
    CHECK(address_space_to_flatview(&as) == held && dirty_starts == 6);
    memory_region_set_log(&ram, false, DIRTY_MEMORY_VGA);
    CHECK(address_space_to_flatview(&as) == held && dirty_stops == 0);
    flatview_unref(held);

    dirty_event_count = 0;
    memory_region_clear_dirty_bitmap(&ram, 0x2800, 0x4800);
    CHECK(dirty_event_count == 4);
    for (unsigned i = 0; i < 2; i++) {
        dirty_expect(2*i, 'c', i, &ram, 0x2800, 0x3800, 0x1800, false);
        dirty_expect(2*i+1, 'c', i, &ram, 0x6000, 0x10000, 0x1000, false);
    }
    dirty_event_count = 0;
    memory_region_clear_dirty_bitmap(&ram, 0x4000, 0x2000);
    memory_region_clear_dirty_bitmap(&ram, 0x1000, 0);
    memory_region_clear_dirty_bitmap(&inactive, 0, 0x1000);
    CHECK(dirty_event_count == 0);

    for (unsigned final = 0; final < 2; final++) {
        dirty_event_count = 0;
        memory_global_dirty_log_sync(final);
        CHECK(dirty_event_count == 7);
        for (unsigned i = 0; i < 2; i++) {
            dirty_expect(3*i, 's', i, &ram, 0x1000, 0x2000, 0x3000, false);
            dirty_expect(3*i+1, 's', i, &ram, 0x6000, 0x10000, 0x2000, false);
            dirty_expect(3*i+2, 's', i, &peer, 0, 0x20000, 0x2000, false);
        }
        dirty_expect(6, 'g', 2, NULL, 0, 0, 0, final);
    }

    memory_region_reset_dirty(&ram, 0, 0x10000, DIRTY_MEMORY_VGA);
    memory_region_set_dirty(&ram, 0x1100, 1);
    memory_region_set_dirty(&ram, 0x6100, 1);
    dirty_event_count = 0;
    DirtyBitmapSnapshot *image = memory_region_snapshot_and_clear_dirty(&ram, 0, 0x10000, DIRTY_MEMORY_VGA);
    CHECK(image && dirty_event_count == 12);
    for (unsigned i = 0; i < 2; i++) {
        dirty_expect(2*i, 's', i, &ram, 0x1000, 0x2000, 0x3000, false);
        dirty_expect(2*i+1, 's', i, &ram, 0x6000, 0x10000, 0x2000, false);
        dirty_expect(5+2*i, 'c', i, &ram, 0x1000, 0x2000, 0x3000, false);
        dirty_expect(6+2*i, 'c', i, &ram, 0x6000, 0x10000, 0x2000, false);
    }
    dirty_expect(4, 'g', 2, NULL, 0, 0, 0, false);
    for (unsigned i = 0; i < 3; i++) { dirty_expect(9+i, 'a', i, NULL, 0, 0, 0, false); }
    for (hwaddr page = 0; page < 0x10000; page += TARGET_PAGE_SIZE) {
        bool expected = page == (0x1100 & TARGET_PAGE_MASK) || page == (0x6100 & TARGET_PAGE_MASK);
        CHECK(memory_region_snapshot_get_dirty(&ram, image, page, TARGET_PAGE_SIZE) == expected);
    }
    CHECK(memory_region_snapshot_get_dirty(&ram, image, 0x1100, 1));
    CHECK(memory_region_snapshot_get_dirty(&ram, image, 0x1100, 1));
    dirty_event_count = 0;
    DirtyBitmapSnapshot *clean = memory_region_snapshot_and_clear_dirty(&ram, 0, 0x10000, DIRTY_MEMORY_VGA);
    CHECK(!memory_region_snapshot_get_dirty(&ram, clean, 0, 0x10000));
    CHECK(memory_region_snapshot_get_dirty(&ram, image, 0x6100, 1));
    g_free(clean); g_free(image);
    memory_region_set_dirty(&ram, 0x1100, 1);
    memory_region_set_dirty(&ram, 0x6100, 1);
    memory_region_reset_dirty(&ram, 0x1000, TARGET_PAGE_SIZE, DIRTY_MEMORY_VGA);
    dirty_event_count = 0;
    image = memory_region_snapshot_and_clear_dirty(&ram, 0, 0x10000, DIRTY_MEMORY_VGA);
    CHECK(!memory_region_snapshot_get_dirty(&ram, image, 0x1100, 1));
    CHECK(memory_region_snapshot_get_dirty(&ram, image, 0x6100, 1));
    g_free(image);
    memory_region_set_log(&ram, false, DIRTY_MEMORY_VGA);
    CHECK(dirty_stops == 6 && !memory_region_is_logging(&ram, DIRTY_MEMORY_VGA));
    CHECK(memory_region_is_logging(&ram, DIRTY_MEMORY_CODE));
    for (unsigned i = 0; i < 3; i++) { memory_listener_unregister(&observers[i].listener); }
    address_space_destroy(&as);
    fprintf(stdout, "memory dirty: aliases=2 listeners=3 nesting=1 clipping=4 sync=2 snapshot=3 reset=1\n");
}

typedef struct GlobalDirtyObserver {
    MemoryListener listener;
    unsigned id;
} GlobalDirtyObserver;
static char global_dirty_trace[128];
static unsigned global_dirty_trace_length;
static int global_dirty_failure = -1;
static void global_dirty_record(MemoryListener *l, char kind)
{
    GlobalDirtyObserver *state = container_of(l, GlobalDirtyObserver, listener);
    CHECK(global_dirty_trace_length + 2 < sizeof(global_dirty_trace));
    global_dirty_trace[global_dirty_trace_length++] = kind;
    global_dirty_trace[global_dirty_trace_length++] = '0' + state->id;
    global_dirty_trace[global_dirty_trace_length] = 0;
}
static bool global_dirty_begin(MemoryListener *l, Error **errp)
{
    GlobalDirtyObserver *state = container_of(l, GlobalDirtyObserver, listener);
    global_dirty_record(l, 'b');
    CHECK(global_dirty_tracking != 0);
    if (state->id == global_dirty_failure) {
        error_setg(errp, "injected dirty-log observer failure");
        return false;
    }
    return true;
}
static void global_dirty_end(MemoryListener *l) { global_dirty_record(l, 'e'); }
static void global_dirty_expect(const char *text)
{
    if (strcmp(global_dirty_trace, text)) {
        fprintf(stderr, "global dirty trace: %s expected: %s\n", global_dirty_trace, text);
    }
    CHECK(!strcmp(global_dirty_trace, text));
    global_dirty_trace_length = 0;
    global_dirty_trace[0] = 0;
}
static void global_dirty_contracts(void)
{
    static MemoryRegion top, ram, local;
    static AddressSpace as;
    static GlobalDirtyObserver observers[5];
    Error *error = NULL;
    CHECK(global_dirty_tracking == 0 && !runstate_is_running());
    memory_region_init(&top, NULL, "global-dirty-root", 0x10000);
    memory_region_init_ram_nomigrate(&ram, NULL, "global-dirty-ram", 0x2000, &error);
    CHECK(!error && ram.ram_block);
    memory_region_init_ram_nomigrate(&local, NULL, "global-dirty-local", 0x2000, &error);
    CHECK(!error && local.ram_block);
    qemu_ram_set_migratable(ram.ram_block);
    memory_region_add_subregion(&top, 0, &ram);
    memory_region_add_subregion(&top, 0x4000, &local);
    address_space_init(&as, &top, "global-dirty-space");
    for (unsigned i = 0; i < 5; i++) {
        observers[i].id = i;
        observers[i].listener = (MemoryListener) {
            .name = "global-dirty-contract", .priority = 80+i,
            .log_global_start = i == 1 ? NULL : global_dirty_begin,
            .log_global_stop = global_dirty_end,
        };
        if (i < 4) { memory_listener_register(&observers[i].listener, &as); }
    }
    for (unsigned failure = 0; failure < 2; failure++) {
        global_dirty_failure = failure ? 0 : 2;
        FlatView *held = address_space_get_flatview(&as);
        CHECK(!memory_global_dirty_log_start(GLOBAL_DIRTY_MIGRATION, &error));
        CHECK(error && strstr(error_get_pretty(error), "injected dirty-log observer failure"));
        error_free(error); error = NULL;
        CHECK(global_dirty_tracking == 0 && address_space_to_flatview(&as) == held);
        CHECK(!memory_region_is_logging(&ram, DIRTY_MEMORY_MIGRATION));
        flatview_unref(held);
        global_dirty_expect(failure ? "b0" : "b0b2e1e0");
    }
    global_dirty_failure = -1;
    CHECK(memory_global_dirty_log_start(GLOBAL_DIRTY_MIGRATION, &error) && !error);
    global_dirty_expect("b0b2b3");
    CHECK(memory_region_is_logging(&ram, DIRTY_MEMORY_MIGRATION));
    CHECK(!memory_region_is_logging(&local, DIRTY_MEMORY_MIGRATION));
    memory_listener_register(&observers[4].listener, &as);
    global_dirty_expect("b4");
    memory_listener_unregister(&observers[4].listener);
    global_dirty_expect("");
    FlatView *held = address_space_get_flatview(&as);
    CHECK(memory_global_dirty_log_start(GLOBAL_DIRTY_MIGRATION, &error));
    CHECK(memory_global_dirty_log_start(GLOBAL_DIRTY_DIRTY_RATE, &error));
    CHECK(memory_global_dirty_log_start(GLOBAL_DIRTY_LIMIT, &error));
    CHECK(global_dirty_tracking == GLOBAL_DIRTY_MASK && address_space_to_flatview(&as) == held);
    flatview_unref(held);
    global_dirty_expect("");
    runstate_set(RUN_STATE_RUNNING);
    memory_global_dirty_log_stop(GLOBAL_DIRTY_DIRTY_RATE | GLOBAL_DIRTY_LIMIT);
    CHECK(global_dirty_tracking == GLOBAL_DIRTY_MIGRATION);
    global_dirty_expect("");
    memory_global_dirty_log_stop(GLOBAL_DIRTY_MIGRATION);
    CHECK(global_dirty_tracking == 0 && !memory_region_is_logging(&ram, DIRTY_MEMORY_MIGRATION));
    global_dirty_expect("e3e2e1e0");

    runstate_set(RUN_STATE_PAUSED);
    CHECK(memory_global_dirty_log_start(GLOBAL_DIRTY_MIGRATION | GLOBAL_DIRTY_DIRTY_RATE, &error));
    global_dirty_expect("b0b2b3");
    memory_global_dirty_log_stop(GLOBAL_DIRTY_MIGRATION);
    memory_global_dirty_log_stop(GLOBAL_DIRTY_DIRTY_RATE);
    vm_state_notify(false, RUN_STATE_PAUSED);
    CHECK(global_dirty_tracking == (GLOBAL_DIRTY_MIGRATION | GLOBAL_DIRTY_DIRTY_RATE));
    global_dirty_expect("");
    runstate_set(RUN_STATE_RUNNING);
    vm_state_notify(true, RUN_STATE_RUNNING);
    CHECK(global_dirty_tracking == 0);
    global_dirty_expect("e3e2e1e0");
    vm_state_notify(true, RUN_STATE_RUNNING);
    global_dirty_expect("");

    runstate_set(RUN_STATE_PAUSED);
    CHECK(memory_global_dirty_log_start(GLOBAL_DIRTY_MIGRATION | GLOBAL_DIRTY_DIRTY_RATE, &error));
    global_dirty_expect("b0b2b3");
    memory_global_dirty_log_stop(GLOBAL_DIRTY_MIGRATION | GLOBAL_DIRTY_DIRTY_RATE);
    CHECK(memory_global_dirty_log_start(GLOBAL_DIRTY_MIGRATION, &error));
    CHECK(global_dirty_tracking == GLOBAL_DIRTY_MIGRATION);
    global_dirty_expect("");
    runstate_set(RUN_STATE_RUNNING);
    vm_state_notify(true, RUN_STATE_RUNNING);
    CHECK(global_dirty_tracking == GLOBAL_DIRTY_MIGRATION);
    global_dirty_expect("");

    runstate_set(RUN_STATE_PAUSED);
    memory_global_dirty_log_stop(GLOBAL_DIRTY_MIGRATION);
    CHECK(memory_global_dirty_log_start(GLOBAL_DIRTY_LIMIT, &error));
    CHECK(global_dirty_tracking == GLOBAL_DIRTY_LIMIT);
    global_dirty_expect("e3e2e1e0b0b2b3");
    memory_global_dirty_log_stop(GLOBAL_DIRTY_LIMIT);
    CHECK(memory_global_dirty_log_start(GLOBAL_DIRTY_LIMIT, &error));
    CHECK(global_dirty_tracking == GLOBAL_DIRTY_LIMIT);
    global_dirty_expect("");
    runstate_set(RUN_STATE_RUNNING);
    vm_state_notify(true, RUN_STATE_RUNNING);
    CHECK(global_dirty_tracking == GLOBAL_DIRTY_LIMIT);
    global_dirty_expect("");
    memory_global_dirty_log_stop(GLOBAL_DIRTY_LIMIT);
    CHECK(global_dirty_tracking == 0);
    global_dirty_expect("e3e2e1e0");
    runstate_set(RUN_STATE_PAUSED);
    vm_state_notify(false, RUN_STATE_PAUSED);
    for (unsigned i = 0; i < 4; i++) { memory_listener_unregister(&observers[i].listener); }
    qemu_ram_unset_migratable(ram.ram_block);
    address_space_destroy(&as);
    fprintf(stdout, "memory global dirty: rollback=2 reasons=3 replay=1 postponed=1 cancel=2 restart=1\n");
}

static unsigned ram_service_resize_count;
static uint64_t ram_service_resize_size;
static void *ram_service_resize_host;
static void ram_service_resized(const char *name, uint64_t size, void *host)
{
    CHECK(name && host);
    ram_service_resize_count++;
    ram_service_resize_size = size;
    ram_service_resize_host = host;
}
static void ram_service_contracts(void)
{
    static MemoryRegion top, fixed, grow, aliases[2], plain;
    static MemoryRegion registered[6];
    static AddressSpace as;
    Error *error = NULL;
    memory_region_init(&top, NULL, "ram-service-root", 0x20000);
    memory_region_init_io(&plain, NULL, &io, NULL, "ram-service-io", 0x1000);
    CHECK(memory_region_init_ram_nomigrate(&fixed, NULL, "ram-service-fixed", 0x4000, &error));
    CHECK(!error && fixed.ram_block && !qemu_ram_is_migratable(fixed.ram_block));
    uint8_t *host = memory_region_get_ram_ptr(&fixed);
    CHECK(host && memory_region_get_ram_addr(&fixed) != RAM_ADDR_INVALID);
    CHECK(memory_region_get_ram_addr(&plain) == RAM_ADDR_INVALID);
    CHECK(memory_region_get_ram_addr(&top) == RAM_ADDR_INVALID);
    memory_region_init_alias(&aliases[0], NULL, "ram-service-alias-0", &fixed, 0x180, 0x1000);
    memory_region_init_alias(&aliases[1], NULL, "ram-service-alias-1", &aliases[0], 0x80, 0x100);
    CHECK(memory_region_get_ram_ptr(&aliases[0]) == host + 0x180);
    CHECK(memory_region_get_ram_ptr(&aliases[1]) == host + 0x200);
    CHECK(memory_region_get_ram_addr(&aliases[1]) == RAM_ADDR_INVALID);
    CHECK(memory_region_get_fd(&fixed) == -1);
    CHECK(memory_region_get_fd(&aliases[0]) == -1 && memory_region_get_fd(&aliases[1]) == -1);
    memory_region_set_alias_offset(&aliases[0], 0x280);
    CHECK(memory_region_get_ram_ptr(&aliases[1]) == host + 0x300);
    memset(host + 0x300, 0x67, 0x100);
    uint8_t *aliased = memory_region_get_ram_ptr(&aliases[1]);
    aliased[7] = 0x29;
    CHECK(host[0x307] == 0x29 && host[0x306] == 0x67 && host[0x308] == 0x67);
    const unsigned offsets[] = { 0, 1, 0x307, 0x1fff, 0x3fff };
    rcu_read_lock();
    for (unsigned i = 0; i < G_N_ELEMENTS(offsets); i++) {
        ram_addr_t offset = RAM_ADDR_INVALID;
        CHECK(memory_region_from_host(host + offsets[i], &offset) == &fixed);
        CHECK(offset == offsets[i]);
    }
    uint8_t outside = 0;
    ram_addr_t offset = RAM_ADDR_INVALID;
    CHECK(memory_region_from_host(&outside, &offset) == NULL);
    rcu_read_unlock();
    memory_region_msync(&fixed, 0x300, 0x100);
    memory_region_writeback(&fixed, 0x300, 0x100);
    memory_region_set_log(&fixed, true, DIRTY_MEMORY_VGA);
    memory_region_writeback(&fixed, 0x300, 0x100);
    memory_region_set_log(&fixed, false, DIRTY_MEMORY_VGA);
    memory_region_msync(&plain, 0, 0x100);
    memory_region_writeback(&plain, 0, 0x100);
    CHECK(host[0x307] == 0x29 && host[0x306] == 0x67 && host[0x308] == 0x67);
    memory_region_ram_resize(&fixed, 0x8000, &error);
    CHECK(error && memory_region_size(&fixed) == 0x4000 && memory_region_get_ram_ptr(&fixed) == host);
    error_free(error); error = NULL;

    CHECK(memory_region_init_resizeable_ram(&grow, NULL, "ram-service-grow", 0x2000, 0x6000,
                                            ram_service_resized, &error));
    CHECK(!error && grow.ram_block);
    memory_region_add_subregion(&top, 0x10000, &grow);
    address_space_init(&as, &top, "ram-service-space");
    uint32_t value = 0x19283746, result = 0;
    CHECK(address_space_write(&as, 0x10020, MEMTXATTRS_UNSPECIFIED, &value, 4) == MEMTX_OK);
    FlatView *held = address_space_get_flatview(&as);
    memory_region_ram_resize(&grow, 0x8000, &error);
    CHECK(error && memory_region_size(&grow) == 0x2000 && ram_service_resize_count == 0);
    CHECK(address_space_to_flatview(&as) == held);
    error_free(error); error = NULL;
    flatview_unref(held);
    CHECK(address_space_read(&as, 0x13000, MEMTXATTRS_UNSPECIFIED, &result, 4) == MEMTX_DECODE_ERROR);
    memory_region_ram_resize(&grow, 0x4000, &error);
    CHECK(!error && memory_region_size(&grow) == 0x4000 && ram_service_resize_count == 1);
    CHECK(ram_service_resize_size == 0x4000 && ram_service_resize_host == memory_region_get_ram_ptr(&grow));
    CHECK(address_space_write(&as, 0x13000, MEMTXATTRS_UNSPECIFIED, &value, 4) == MEMTX_OK);
    CHECK(address_space_read(&as, 0x10020, MEMTXATTRS_UNSPECIFIED, &result, 4) == MEMTX_OK && result == value);
    memory_region_ram_resize(&grow, 0x1000, &error);
    CHECK(!error && memory_region_size(&grow) == 0x1000 && ram_service_resize_count == 2);
    CHECK(ram_service_resize_size == 0x1000 && ram_service_resize_host == memory_region_get_ram_ptr(&grow));
    CHECK(address_space_read(&as, 0x11000, MEMTXATTRS_UNSPECIFIED, &result, 4) == MEMTX_DECODE_ERROR);
    CHECK(address_space_read(&as, 0x10020, MEMTXATTRS_UNSPECIFIED, &result, 4) == MEMTX_OK && result == value);
    memory_region_ram_resize(&grow, 0xf00, &error);
    CHECK(!error && memory_region_size(&grow) == 0xf00 && ram_service_resize_count == 3);
    CHECK(ram_service_resize_size == 0xf00);
    CHECK(address_space_read(&as, 0x10f00, MEMTXATTRS_UNSPECIFIED, &result, 4) == MEMTX_DECODE_ERROR);
    memory_region_del_subregion(&top, &grow);
    address_space_destroy(&as);

    DeviceState *device = qdev_new("lqemu-dispatch-guard-device");
    object_property_add_child(object_get_root(), "ram-service-device", OBJECT(device));
    for (unsigned owner_kind = 0; owner_kind < 2; owner_kind++) {
        Object *owner = owner_kind ? OBJECT(device) : NULL;
        unsigned base = owner_kind * 3;
        const char *names[] = { "ram-service-registered-ram", "ram-service-registered-rom", "ram-service-registered-rom-device",
                               "ram-service-device-ram", "ram-service-device-rom", "ram-service-device-rom-device" };
        CHECK(memory_region_init_ram(&registered[base], owner, names[base], 0x1000, &error));
        CHECK(memory_region_init_rom(&registered[base+1], owner, names[base+1], 0x1000, &error));
        CHECK(memory_region_init_rom_device(&registered[base+2], owner, &io, (void *)9,
                                            names[base+2], 0x1000, &error));
        for (unsigned i = base; i < base+3; i++) {
            CHECK(!error && registered[i].ram_block && qemu_ram_is_migratable(registered[i].ram_block));
            CHECK(strstr(qemu_ram_get_idstr(registered[i].ram_block), names[i]) != NULL);
            CHECK(registered[i].owner == owner);
            if (owner) { CHECK(memory_region_owner(&registered[i]) == owner); }
            CHECK(memory_region_get_ram_ptr(&registered[i]) != NULL);
        }
        CHECK(registered[base].ram && !registered[base].readonly);
        CHECK(registered[base+1].ram && registered[base+1].readonly);
        CHECK(registered[base+2].rom_device && registered[base+2].romd_mode);
    }
    object_unparent(OBJECT(device)); object_unref(OBJECT(device));
    drain_call_rcu();
    fprintf(stdout, "memory RAM services: aliases=2 host=5 miss=1 resize=3 errors=2 registration=6 sync=anonymous\n");
}

typedef struct ContractIommu {
    IOMMUMemoryRegion parent;
    uint64_t step;
    unsigned translations, replays, flag_calls;
    int last_index;
    IOMMUAccessFlags last_access;
    IOMMUNotifierFlag before[16], after[16];
    bool reject, all_mapped;
} ContractIommu;
typedef struct ContractIommuObserver {
    IOMMUNotifier notifier;
    unsigned id, count;
    IOMMUTLBEntry entries[16];
} ContractIommuObserver;
static unsigned iommu_delivery_order[32], iommu_delivery_count;
static void iommu_capture(IOMMUNotifier *n, IOMMUTLBEntry *entry)
{
    ContractIommuObserver *observer = container_of(n, ContractIommuObserver, notifier);
    CHECK(observer->count < G_N_ELEMENTS(observer->entries));
    CHECK(iommu_delivery_count < G_N_ELEMENTS(iommu_delivery_order));
    observer->entries[observer->count++] = *entry;
    iommu_delivery_order[iommu_delivery_count++] = observer->id;
}
static IOMMUTLBEntry iommu_translate_contract(IOMMUMemoryRegion *iommu,
                                              hwaddr address, IOMMUAccessFlags access,
                                              int index)
{
    ContractIommu *state = (ContractIommu *)iommu;
    state->translations++;
    state->last_index = index;
    state->last_access = access;
    return (IOMMUTLBEntry) { .target_as = &address_space_memory,
        .iova = address, .translated_addr = 0x100000 + address + index * 0x10000,
        .addr_mask = state->step - 1,
        .perm = state->all_mapped || !(address / state->step % 2) ? IOMMU_RW : IOMMU_NONE };
}
static uint64_t iommu_page_contract(IOMMUMemoryRegion *iommu)
{ return ((ContractIommu *)iommu)->step; }
static int iommu_indexes_contract(IOMMUMemoryRegion *iommu) { return 3; }
static int iommu_index_contract(IOMMUMemoryRegion *iommu, MemTxAttrs attrs)
{ return attrs.secure ? 1 : 2; }
static int iommu_attr_contract(IOMMUMemoryRegion *iommu, enum IOMMUMemoryRegionAttr attr, void *value)
{
    CHECK(attr == IOMMU_ATTR_SPAPR_TCE_FD);
    *(int *)value = 42;
    return 0;
}
static int iommu_flags_contract(IOMMUMemoryRegion *iommu, IOMMUNotifierFlag before,
                                 IOMMUNotifierFlag after, Error **errp)
{
    ContractIommu *state = (ContractIommu *)iommu;
    CHECK(state->flag_calls < G_N_ELEMENTS(state->before));
    state->before[state->flag_calls] = before;
    state->after[state->flag_calls++] = after;
    if (state->reject) {
        error_setg(errp, "injected IOMMU flag rejection");
        return -EPERM;
    }
    return 0;
}
static void iommu_replay_contract(IOMMUMemoryRegion *iommu, IOMMUNotifier *n)
{
    ContractIommu *state = (ContractIommu *)iommu;
    state->replays++;
    IOMMUTLBEntry entry = { .target_as = &address_space_memory, .iova = 0x70,
        .translated_addr = 0x9000, .addr_mask = 0xf, .perm = IOMMU_RO };
    n->notify(n, &entry);
}
static void iommu_default_class(ObjectClass *klass, void *data)
{ IOMMU_MEMORY_REGION_CLASS(klass)->translate = iommu_translate_contract; }
static void iommu_custom_class(ObjectClass *klass, void *data)
{
    IOMMUMemoryRegionClass *methods = IOMMU_MEMORY_REGION_CLASS(klass);
    methods->get_min_page_size = iommu_page_contract;
    methods->num_indexes = iommu_indexes_contract;
    methods->attrs_to_index = iommu_index_contract;
    methods->get_attr = iommu_attr_contract;
    methods->notify_flag_changed = iommu_flags_contract;
}
static void iommu_expect_order(unsigned count, unsigned first, unsigned second)
{
    CHECK(iommu_delivery_count == count);
    if (count) { CHECK(iommu_delivery_order[0] == first); }
    if (count > 1) { CHECK(iommu_delivery_order[1] == second); }
    iommu_delivery_count = 0;
}
static void iommu_contracts(void)
{
    static const TypeInfo base_type = { .name = "lqemu-contract-iommu-default",
        .parent = TYPE_IOMMU_MEMORY_REGION, .instance_size = sizeof(ContractIommu),
        .class_init = iommu_default_class };
    static const TypeInfo custom_type = { .name = "lqemu-contract-iommu-custom",
        .parent = "lqemu-contract-iommu-default", .class_init = iommu_custom_class };
    static ContractIommu defaults, custom, wide;
    static MemoryRegion aliases[2];
    ContractIommuObserver observers[6] = {0}, replay = {0};
    type_register_static(&base_type); type_register_static(&custom_type);
    memory_region_init_iommu(&defaults, sizeof(defaults), base_type.name, NULL,
                             "iommu-default", 3 * TARGET_PAGE_SIZE + 17);
    defaults.step = TARGET_PAGE_SIZE;
    CHECK(memory_region_is_iommu(MEMORY_REGION(&defaults)) && MEMORY_REGION(&defaults)->terminates);
    CHECK(QLIST_EMPTY(&defaults.parent.iommu_notify) && defaults.parent.iommu_notify_flags == IOMMU_NOTIFIER_NONE);
    CHECK(memory_region_iommu_get_min_page_size(&defaults.parent) == TARGET_PAGE_SIZE);
    CHECK(memory_region_iommu_num_indexes(&defaults.parent) == 1);
    CHECK(memory_region_iommu_attrs_to_index(&defaults.parent, (MemTxAttrs){.secure = 1}) == 0);
    int value = -99;
    CHECK(memory_region_iommu_get_attr(&defaults.parent, IOMMU_ATTR_SPAPR_TCE_FD, &value) == -EINVAL && value == -99);
    iommu_notifier_init(&replay.notifier, iommu_capture, IOMMU_NOTIFIER_MAP, 0, UINT64_MAX, 0);
    CHECK(memory_region_register_iommu_notifier(MEMORY_REGION(&defaults), &replay.notifier, &error_abort) == 0);
    CHECK(defaults.parent.iommu_notify_flags == IOMMU_NOTIFIER_MAP);
    memory_region_unregister_iommu_notifier(MEMORY_REGION(&defaults), &replay.notifier);
    CHECK(defaults.parent.iommu_notify_flags == IOMMU_NOTIFIER_NONE && QLIST_EMPTY(&defaults.parent.iommu_notify));
    memory_region_iommu_replay(&defaults.parent, &replay.notifier);
    CHECK(defaults.translations == 4 && defaults.last_index == 0 && defaults.last_access == IOMMU_NONE);
    CHECK(replay.count == 2 && replay.entries[0].iova == 0 && replay.entries[1].iova == 2 * TARGET_PAGE_SIZE);
    iommu_delivery_count = 0; replay.count = 0;

    memory_region_init_iommu(&custom, sizeof(custom), custom_type.name, NULL, "iommu-custom", 0x2800);
    custom.step = 0x1000;
    CHECK(memory_region_iommu_get_min_page_size(&custom.parent) == 0x1000);
    CHECK(memory_region_iommu_num_indexes(&custom.parent) == 3);
    CHECK(memory_region_iommu_attrs_to_index(&custom.parent, (MemTxAttrs){.secure = 1}) == 1);
    CHECK(memory_region_iommu_attrs_to_index(&custom.parent, (MemTxAttrs){0}) == 2);
    CHECK(memory_region_iommu_get_attr(&custom.parent, IOMMU_ATTR_SPAPR_TCE_FD, &value) == 0 && value == 42);
    replay.notifier.iommu_idx = 2;
    memory_region_iommu_replay(&custom.parent, &replay.notifier);
    CHECK(custom.translations == 3 && custom.last_index == 2 && custom.last_access == IOMMU_NONE);
    CHECK(replay.count == 2 && replay.entries[1].iova == 0x2000 && replay.entries[1].translated_addr == 0x122000);
    iommu_delivery_count = 0; replay.count = 0;
    IOMMUMemoryRegionClass *methods = IOMMU_MEMORY_REGION_GET_CLASS(&custom.parent);
    methods->replay = iommu_replay_contract;
    memory_region_iommu_replay(&custom.parent, &replay.notifier);
    CHECK(custom.translations == 3 && custom.replays == 1 && replay.count == 1);
    CHECK(replay.entries[0].iova == 0x70 && replay.entries[0].translated_addr == 0x9000 && replay.entries[0].perm == IOMMU_RO);
    methods->replay = NULL;
    iommu_delivery_count = 0; replay.count = 0;
    memory_region_init_iommu(&wide, sizeof(wide), custom_type.name, NULL, "iommu-wide", UINT64_MAX);
    wide.step = UINT64_C(1) << 63; wide.all_mapped = true;
    memory_region_iommu_replay(&wide.parent, &replay.notifier);
    CHECK(wide.translations == 2 && replay.count == 2 && replay.entries[1].iova == wide.step);
    iommu_delivery_count = 0;

    memory_region_init_alias(&aliases[0], NULL, "iommu-alias-0", MEMORY_REGION(&custom), 0x100, 0x1000);
    memory_region_init_alias(&aliases[1], NULL, "iommu-alias-1", &aliases[0], 0x80, 0x100);
    for (unsigned i = 0; i < 6; i++) {
        observers[i].id = i;
        iommu_notifier_init(&observers[i].notifier, iommu_capture,
            i == 0 || i == 2 ? IOMMU_NOTIFIER_MAP : i == 3 ? IOMMU_NOTIFIER_DEVIOTLB_UNMAP :
            i == 5 ? IOMMU_NOTIFIER_IOTLB_EVENTS : IOMMU_NOTIFIER_UNMAP,
            i == 3 ? 0x2100 : i == 4 ? 0x8000 : 0,
            i == 3 ? 0x21ff : i == 4 ? 0x8fff : 0xffff, i == 2 ? 2 : 1);
    }
    for (unsigned i = 0; i < 3; i++) {
        CHECK(memory_region_register_iommu_notifier(&aliases[1], &observers[i].notifier, &error_abort) == 0);
    }
    CHECK(custom.flag_calls == 2 && custom.parent.iommu_notify_flags == IOMMU_NOTIFIER_IOTLB_EVENTS);
    custom.reject = true;
    Error *error = NULL;
    CHECK(memory_region_register_iommu_notifier(&aliases[1], &observers[3].notifier, &error) == -EPERM);
    CHECK(error && strstr(error_get_pretty(error), "injected IOMMU flag rejection"));
    error_free(error);
    CHECK(custom.flag_calls == 3 && custom.parent.iommu_notify_flags == IOMMU_NOTIFIER_IOTLB_EVENTS);
    IOMMUTLBEvent event = { .type = IOMMU_NOTIFIER_DEVIOTLB_UNMAP,
        .entry = { .target_as = &address_space_memory, .iova = 0x2000,
            .translated_addr = 0xabc000, .addr_mask = 0xfff, .perm = IOMMU_NONE } };
    memory_region_notify_iommu(&custom.parent, 1, event);
    iommu_expect_order(0, 0, 0);
    custom.reject = false;
    CHECK(memory_region_register_iommu_notifier(&aliases[1], &observers[3].notifier, &error_abort) == 0);
    CHECK(memory_region_register_iommu_notifier(&aliases[1], &observers[4].notifier, &error_abort) == 0);
    memory_region_notify_iommu(&custom.parent, 1, event);
    iommu_expect_order(1, 3, 0);
    CHECK(observers[3].entries[0].iova == 0x2100 && observers[3].entries[0].addr_mask == 0xff);
    CHECK(observers[3].entries[0].translated_addr == 0xabc000 && event.entry.iova == 0x2000 && event.entry.addr_mask == 0xfff);
    event.type = IOMMU_NOTIFIER_MAP; event.entry.iova = 0x2000;
    event.entry.addr_mask = 0xff; event.entry.perm = IOMMU_RW;
    memory_region_notify_iommu(&custom.parent, 1, event); iommu_expect_order(1, 0, 0);
    memory_region_notify_iommu(&custom.parent, 2, event); iommu_expect_order(1, 2, 0);
    memory_region_notify_iommu(&custom.parent, 0, event); iommu_expect_order(0, 0, 0);
    CHECK(memory_region_register_iommu_notifier(&aliases[1], &observers[5].notifier, &error_abort) == 0);
    memory_region_notify_iommu(&custom.parent, 1, event); iommu_expect_order(2, 5, 0);
    event.type = IOMMU_NOTIFIER_UNMAP; event.entry.perm = IOMMU_NONE;
    memory_region_notify_iommu(&custom.parent, 1, event); iommu_expect_order(2, 5, 1);
    unsigned before = observers[5].count;
    memory_region_unmap_iommu_notifier_range(&observers[5].notifier);
    iommu_expect_order(1, 5, 0);
    CHECK(observers[5].count == before + 1 && observers[5].entries[before].iova == 0 &&
          observers[5].entries[before].addr_mask == 0xffff && observers[5].entries[before].perm == IOMMU_NONE &&
          observers[5].entries[before].target_as == &address_space_memory);
    for (int i = 5; i >= 0; i--) { memory_region_unregister_iommu_notifier(&aliases[1], &observers[i].notifier); }
    CHECK(custom.flag_calls == 7 && custom.parent.iommu_notify_flags == IOMMU_NOTIFIER_NONE && QLIST_EMPTY(&custom.parent.iommu_notify));
    const unsigned old_flags[] = {0, 2, 3, 3, 7, 3, 2}, new_flags[] = {2, 3, 7, 7, 3, 2, 0};
    for (unsigned i = 0; i < 7; i++) { CHECK(custom.before[i] == old_flags[i] && custom.after[i] == new_flags[i]); }
    CHECK(memory_global_dirty_log_start(GLOBAL_DIRTY_MIGRATION, &error_abort));
    CHECK(memory_region_is_logging(MEMORY_REGION(&custom), DIRTY_MEMORY_MIGRATION));
    CHECK(!memory_region_is_logging(MEMORY_REGION(&custom), DIRTY_MEMORY_CODE));
    runstate_set(RUN_STATE_RUNNING);
    memory_global_dirty_log_stop(GLOBAL_DIRTY_MIGRATION);
    runstate_set(RUN_STATE_PAUSED);
    CHECK(!memory_region_is_logging(MEMORY_REGION(&custom), DIRTY_MEMORY_MIGRATION));
    fprintf(stdout, "memory IOMMU: aliases=2 flags=7 reject=1 filter=3 order=2 clip=1 replay=4 defaults=4 attrs=1\n");
}

typedef struct ContractDiscard {
    Object parent;
    MemoryRegion *region;
    unsigned populated, queries, registrations, removals;
    hwaddr query_offset, query_length;
    RamDiscardListener *active;
} ContractDiscard;
typedef struct DiscardReplay {
    MemoryRegionSection ranges[4];
    unsigned count, fail_at;
} DiscardReplay;
typedef struct DiscardObserver {
    RamDiscardListener listener;
    DiscardReplay population, discard;
} DiscardObserver;
static unsigned discard_finalized;
static MemoryRegionSection discard_piece(MemoryRegionSection *range, unsigned page)
{
    hwaddr first = MAX(range->offset_within_region, page * 0x1000);
    hwaddr last = MIN(range->offset_within_region + int128_get64(range->size), (page+1) * 0x1000);
    MemoryRegionSection part = *range;
    part.offset_within_address_space += first - range->offset_within_region;
    part.offset_within_region = first;
    part.size = int128_make64(last > first ? last - first : 0);
    return part;
}
static uint64_t discard_granularity(const RamDiscardManager *manager, const MemoryRegion *region)
{
    CHECK(((ContractDiscard *)manager)->region == region);
    return 0x1000;
}
static bool discard_populated(const RamDiscardManager *manager, const MemoryRegionSection *range)
{
    ContractDiscard *state = (ContractDiscard *)manager;
    CHECK(range->mr == state->region);
    state->queries++;
    state->query_offset = range->offset_within_region;
    state->query_length = int128_get64(range->size);
    hwaddr end = state->query_offset + state->query_length;
    for (unsigned page = state->query_offset / 0x1000; page * 0x1000 < end; page++) {
        if (page >= 4 || !(state->populated & BIT(page))) { return false; }
    }
    return true;
}
static int discard_replay_populated(const RamDiscardManager *manager, MemoryRegionSection *range,
                                     ReplayRamPopulate callback, void *context)
{
    ContractDiscard *state = (ContractDiscard *)manager;
    CHECK(range->mr == state->region);
    for (unsigned page = 0; page < 4; page++) {
        MemoryRegionSection part = discard_piece(range, page);
        if ((state->populated & BIT(page)) && int128_nz(part.size)) {
            int result = callback(&part, context);
            if (result) { return result; }
        }
    }
    return 0;
}
static void discard_replay_discarded(const RamDiscardManager *manager, MemoryRegionSection *range,
                                      ReplayRamDiscard callback, void *context)
{
    ContractDiscard *state = (ContractDiscard *)manager;
    CHECK(range->mr == state->region);
    for (unsigned page = 0; page < 4; page++) {
        MemoryRegionSection part = discard_piece(range, page);
        if (!(state->populated & BIT(page)) && int128_nz(part.size)) { callback(&part, context); }
    }
}
static int discard_capture(MemoryRegionSection *range, void *context)
{
    DiscardReplay *record = context;
    CHECK(record->count < G_N_ELEMENTS(record->ranges));
    record->ranges[record->count++] = *range;
    return record->fail_at == record->count ? -EIO : 0;
}
static void discard_capture_void(MemoryRegionSection *range, void *context)
{ CHECK(discard_capture(range, context) == 0); }
static int discard_observer_populate(RamDiscardListener *listener, MemoryRegionSection *range)
{
    DiscardObserver *observer = container_of(listener, DiscardObserver, listener);
    CHECK(listener->section && listener->double_discard_supported);
    return discard_capture(range, &observer->population);
}
static void discard_observer_discard(RamDiscardListener *listener, MemoryRegionSection *range)
{
    DiscardObserver *observer = container_of(listener, DiscardObserver, listener);
    CHECK(listener->section && listener->double_discard_supported);
    discard_capture_void(range, &observer->discard);
}
static int discard_forward_populate(MemoryRegionSection *range, void *context)
{
    RamDiscardListener *listener = context;
    return listener->notify_populate(listener, range);
}
static void discard_forward_unpopulate(MemoryRegionSection *range, void *context)
{
    RamDiscardListener *listener = context;
    listener->notify_discard(listener, range);
}
static void discard_register(RamDiscardManager *manager, RamDiscardListener *listener,
                              MemoryRegionSection *range)
{
    ContractDiscard *state = (ContractDiscard *)manager;
    CHECK(!state->active && range->mr == state->region);
    state->active = listener;
    state->registrations++;
    listener->section = memory_region_section_new_copy(range);
    CHECK(discard_replay_populated(manager, listener->section, discard_forward_populate, listener) == 0);
}
static void discard_unregister(RamDiscardManager *manager, RamDiscardListener *listener)
{
    ContractDiscard *state = (ContractDiscard *)manager;
    CHECK(state->active == listener);
    state->removals++;
    for (unsigned page = 0; page < 4; page++) {
        MemoryRegionSection part = discard_piece(listener->section, page);
        if ((state->populated & BIT(page)) && int128_nz(part.size)) { discard_forward_unpopulate(&part, listener); }
    }
    memory_region_section_free_copy(listener->section);
    listener->section = NULL;
    state->active = NULL;
}
static void discard_contract_class(ObjectClass *klass, void *data)
{
    RamDiscardManagerClass *methods = RAM_DISCARD_MANAGER_CLASS(klass);
    methods->get_min_granularity = discard_granularity;
    methods->is_populated = discard_populated;
    methods->replay_populated = discard_replay_populated;
    methods->replay_discarded = discard_replay_discarded;
    methods->register_listener = discard_register;
    methods->unregister_listener = discard_unregister;
}
static void discard_contract_finalize(Object *object)
{ CHECK(!((ContractDiscard *)object)->active); discard_finalized++; }
static void discard_expect(DiscardReplay *record, unsigned index, MemoryRegion *region,
                             hwaddr offset, hwaddr address, hwaddr length)
{
    CHECK(index < record->count);
    MemoryRegionSection *range = &record->ranges[index];
    CHECK(range->mr == region && range->offset_within_region == offset &&
          range->offset_within_address_space == address && int128_get64(range->size) == length);
}
static void translate_success(IOMMUTLBEntry entry, MemoryRegion *region, hwaddr offset,
                               bool expected_read_only, bool expected_discard)
{
    for (unsigned outputs = 0; outputs < 16; outputs++) {
        void *host = (void *)(uintptr_t)1;
        ram_addr_t physical = RAM_ADDR_INVALID;
        bool ro = !expected_read_only, discarded = !expected_discard;
        Error *error = NULL;
        rcu_read_lock();
        CHECK(memory_get_xlat_addr(&entry, outputs & 1 ? &host : NULL,
            outputs & 2 ? &physical : NULL, outputs & 4 ? &ro : NULL,
            outputs & 8 ? &discarded : NULL, &error));
        CHECK(!error);
        CHECK(host == (outputs & 1 ? (uint8_t *)memory_region_get_ram_ptr(region) + offset : (void *)(uintptr_t)1));
        CHECK(physical == (outputs & 2 ? memory_region_get_ram_addr(region) + offset : RAM_ADDR_INVALID));
        CHECK(ro == (outputs & 4 ? expected_read_only : !expected_read_only));
        CHECK(discarded == (outputs & 8 ? expected_discard : !expected_discard));
        rcu_read_unlock();
    }
}
static void translate_failure(IOMMUTLBEntry entry, const char *reason, bool expected_discard)
{
    void *host = (void *)(uintptr_t)1;
    ram_addr_t physical = RAM_ADDR_INVALID;
    bool ro = true, discarded = !expected_discard;
    Error *error = NULL;
    rcu_read_lock();
    CHECK(!memory_get_xlat_addr(&entry, &host, &physical, &ro, &discarded, &error));
    rcu_read_unlock();
    CHECK(error && strstr(error_get_pretty(error), reason));
    CHECK(host == (void *)(uintptr_t)1 && physical == RAM_ADDR_INVALID && ro);
    CHECK(discarded == expected_discard);
    error_free(error);
}
static void discard_translation_contracts(void)
{
    static InterfaceInfo interfaces[] = { { TYPE_RAM_DISCARD_MANAGER }, { } };
    static const TypeInfo manager_type = { .name = "lqemu-contract-discard",
        .parent = TYPE_OBJECT, .instance_size = sizeof(ContractDiscard),
        .class_init = discard_contract_class, .instance_finalize = discard_contract_finalize,
        .interfaces = interfaces };
    static MemoryRegion top, ram, readonly, managed, partial, mmio;
    type_register_static(&manager_type);
    ContractDiscard *state = (ContractDiscard *)object_new(manager_type.name);
    RamDiscardManager *manager = RAM_DISCARD_MANAGER(state);
    memory_region_init(&top, NULL, "discard-translation-root", 0x20000);
    CHECK(memory_region_init_ram_nomigrate(&ram, NULL, "discard-translation-ram", 0x4000, &error_abort));
    CHECK(memory_region_init_ram_nomigrate(&readonly, NULL, "discard-translation-readonly", 0x2000, &error_abort));
    memory_region_set_readonly(&readonly, true);
    CHECK(memory_region_init_ram_nomigrate(&managed, NULL, "discard-translation-managed", 0x4000, &error_abort));
    memory_region_init_io(&mmio, NULL, &io, NULL, "discard-translation-io", 0x1000);
    memory_region_init_alias(&partial, NULL, "discard-translation-alias", &ram, 0x800, 0x1800);
    state->region = &managed; state->populated = 5;
    CHECK(!memory_region_get_ram_discard_manager(&managed) && !memory_region_get_ram_discard_manager(&mmio));
    memory_region_set_ram_discard_manager(&managed, manager);
    CHECK(memory_region_get_ram_discard_manager(&managed) == manager && memory_region_has_ram_discard_manager(&managed));
    memory_region_set_ram_discard_manager(&managed, NULL);
    CHECK(!memory_region_has_ram_discard_manager(&managed));
    memory_region_set_ram_discard_manager(&managed, manager);
    CHECK(ram_discard_manager_get_min_granularity(manager, &managed) == 0x1000);
    MemoryRegionSection section = { .mr = &managed, .offset_within_region = 0x800,
        .offset_within_address_space = 0x123800, .size = int128_make64(0x3000) };
    MemoryRegionSection probe = section;
    probe.size = int128_make64(0x400);
    CHECK(ram_discard_manager_is_populated(manager, &probe));
    probe.offset_within_region = 0xff0; probe.size = int128_make64(0x20);
    CHECK(!ram_discard_manager_is_populated(manager, &probe));
    DiscardReplay populated = {0}, discarded = {0}, rejected = { .fail_at = 1 };
    CHECK(ram_discard_manager_replay_populated(manager, &section, discard_capture, &populated) == 0 && populated.count == 2);
    discard_expect(&populated, 0, &managed, 0x800, 0x123800, 0x800);
    discard_expect(&populated, 1, &managed, 0x2000, 0x125000, 0x1000);
    CHECK(ram_discard_manager_replay_populated(manager, &section, discard_capture, &rejected) == -EIO && rejected.count == 1);
    ram_discard_manager_replay_discarded(manager, &section, discard_capture_void, &discarded);
    CHECK(discarded.count == 2);
    discard_expect(&discarded, 0, &managed, 0x1000, 0x124000, 0x1000);
    discard_expect(&discarded, 1, &managed, 0x3000, 0x126000, 0x800);
    DiscardObserver observer = {0};
    ram_discard_listener_init(&observer.listener, discard_observer_populate, discard_observer_discard, true);
    ram_discard_manager_register_listener(manager, &observer.listener, &section);
    CHECK(state->registrations == 1 && state->active == &observer.listener && observer.population.count == 2);
    discard_expect(&observer.population, 1, &managed, 0x2000, 0x125000, 0x1000);
    ram_discard_manager_unregister_listener(manager, &observer.listener);
    CHECK(state->removals == 1 && !state->active && !observer.listener.section && observer.discard.count == 2);
    discard_expect(&observer.discard, 0, &managed, 0x800, 0x123800, 0x800);

    const hwaddr base = UINT64_C(0x90000000);
    memory_region_add_subregion(&top, 0, &ram);
    memory_region_add_subregion(&top, 0x4000, &partial);
    memory_region_add_subregion(&top, 0x8000, &readonly);
    memory_region_add_subregion(&top, 0x10000, &managed);
    memory_region_add_subregion(&top, 0x18000, &mmio);
    memory_region_add_subregion(get_system_memory(), base, &top);
    IOMMUTLBEntry entry = { .target_as = &address_space_memory, .translated_addr = base + 0x1400,
        .iova = 0, .addr_mask = 0x3ff, .perm = IOMMU_RW };
    translate_success(entry, &ram, 0x1400, false, false);
    entry.perm = IOMMU_RO; translate_success(entry, &ram, 0x1400, true, false);
    entry.perm = IOMMU_WO; translate_success(entry, &ram, 0x1400, false, false);
    entry.perm = IOMMU_RW; entry.translated_addr = base + 0x8400;
    translate_success(entry, &readonly, 0x400, true, false);
    entry.translated_addr = base + 0x4400; translate_success(entry, &ram, 0xc00, false, false);
    entry.translated_addr = base + 0x12000; entry.addr_mask = 0xfff;
    translate_success(entry, &managed, 0x2000, false, true);
    CHECK(state->query_offset == 0x2000 && state->query_length == 0x1000);
    entry.translated_addr = base + 0x18000; translate_failure(entry, "non memory area", false);
    entry.translated_addr = base + 0x1c000; translate_failure(entry, "non memory area", false);
    entry.translated_addr = base + 0x5000; translate_failure(entry, "granularity incompatible", false);
    entry.translated_addr = base + 0x11000; translate_failure(entry, "discarded memory", true);
    state->populated = 15;
    entry.translated_addr = base + 0x13000; entry.addr_mask = 0x1fff;
    translate_failure(entry, "granularity incompatible", true);
    CHECK(state->query_offset == 0x3000 && state->query_length == 0x1000);
    memory_region_del_subregion(get_system_memory(), &top);
    MemoryRegion *children[] = { &ram, &partial, &readonly, &managed, &mmio };
    for (unsigned i = 0; i < G_N_ELEMENTS(children); i++) { memory_region_del_subregion(&top, children[i]); }
    memory_region_set_ram_discard_manager(&managed, NULL);
    drain_call_rcu(); object_unref(OBJECT(state));
    CHECK(discard_finalized == 1);
    fprintf(stdout, "memory discard/translation: replay=3 listener=1 population=2 translations=6 optional=16 failures=5 outputs=atomic\n");
}

static char notice_trace[256];
static unsigned notice_trace_length;
static bool notice_recording, notice_attributes_changing;
static MemoryRegion *notice_region;
static hwaddr notice_event_address;
static unsigned notice_event_width, notice_mask_before, notice_mask_after;
static EventNotifier *notice_notifier;
typedef struct NoticeObserver { MemoryListener listener; unsigned id; } NoticeObserver;
static void notice_record(MemoryListener *listener, char event)
{
    if (!notice_recording) { return; }
    NoticeObserver *state = container_of(listener, NoticeObserver, listener);
    CHECK(notice_trace_length + 2 < sizeof(notice_trace));
    notice_trace[notice_trace_length++] = event;
    notice_trace[notice_trace_length++] = '0' + state->id;
    notice_trace[notice_trace_length] = 0;
}
static void notice_section(MemoryListener *listener, char event, MemoryRegionSection *section)
{
    if (!notice_recording) { return; }
    bool attributes = event != 'd' || !notice_attributes_changing;
    CHECK(section->mr == notice_region && section->fv == address_space_to_flatview(listener->address_space));
    CHECK(section->offset_within_region == 0 && section->offset_within_address_space == 0x400 && int128_get64(section->size) == 0x1000);
    CHECK(section->readonly == attributes && section->nonvolatile == attributes && section->unmergeable == attributes);
    notice_record(listener, event);
}
static void notice_begin(MemoryListener *l) { notice_record(l, 'b'); }
static void notice_commit(MemoryListener *l) { notice_record(l, 'c'); }
static void notice_add(MemoryListener *l, MemoryRegionSection *s) { notice_section(l, 'a', s); }
static void notice_del(MemoryListener *l, MemoryRegionSection *s) { notice_section(l, 'd', s); }
static void notice_keep(MemoryListener *l, MemoryRegionSection *s) { notice_section(l, 'n', s); }
static void notice_log_begin(MemoryListener *l, MemoryRegionSection *s, int before, int after)
{
    if (notice_recording) { CHECK(before == notice_mask_before && after == notice_mask_after); }
    notice_section(l, 's', s);
}
static void notice_log_end(MemoryListener *l, MemoryRegionSection *s, int before, int after)
{
    if (notice_recording) { CHECK(before == notice_mask_before && after == notice_mask_after); }
    notice_section(l, 't', s);
}
static void notice_coalesced_add(MemoryListener *l, MemoryRegionSection *s, hwaddr address, hwaddr length)
{
    if (notice_recording) { CHECK(address == 0x420 && length == 0x40); }
    notice_section(l, 'q', s);
}
static void notice_coalesced_del(MemoryListener *l, MemoryRegionSection *s, hwaddr address, hwaddr length)
{
    if (notice_recording) { CHECK(address == 0x420 && length == 0x40); }
    notice_section(l, 'x', s);
}
static void notice_event(MemoryListener *l, MemoryRegionSection *s, bool match, uint64_t data, EventNotifier *notifier, char event)
{
    if (!notice_recording) { return; }
    CHECK(!s->mr && s->fv == address_space_to_flatview(l->address_space));
    CHECK(s->offset_within_address_space == notice_event_address && int128_get64(s->size) == notice_event_width);
    CHECK(!s->readonly && !s->nonvolatile && !s->unmergeable);
    CHECK(match && data == 0x12345678 && notifier == notice_notifier);
    notice_record(l, event);
}
static void notice_event_add(MemoryListener *l, MemoryRegionSection *s, bool match, uint64_t data, EventNotifier *n)
{ notice_event(l, s, match, data, n, 'e'); }
static void notice_event_del(MemoryListener *l, MemoryRegionSection *s, bool match, uint64_t data, EventNotifier *n)
{ notice_event(l, s, match, data, n, 'f'); }
static void notice_expect(const char *expected)
{
    if (strcmp(notice_trace, expected)) { fprintf(stderr, "notice trace: %s expected: %s\n", notice_trace, expected); }
    CHECK(!strcmp(notice_trace, expected));
    notice_trace_length = 0; notice_trace[0] = 0;
}
static void memory_support_contracts(void)
{
    static MemoryRegion top, empty, ram, device;
    static AddressSpace spaces[2];
    static NoticeObserver observers[4];
    memory_region_init(&top, NULL, "notice-root", 0x4000);
    memory_region_init(&empty, NULL, "notice-empty", 0x4000);
    CHECK(memory_region_init_ram_nomigrate(&ram, NULL, "notice-ram", 0x1000, &error_abort));
    memory_region_add_subregion(&top, 0x400, &ram);
    address_space_init(&spaces[0], &top, "notice-main");
    address_space_init(&spaces[1], &empty, "notice-other");
    for (unsigned i = 0; i < 4; i++) {
        observers[i].id = i;
        observers[i].listener = (MemoryListener) { .name = "notice-contract", .priority = 10+i*10,
            .begin = notice_begin, .commit = notice_commit };
        if (i == 0 || i == 2) {
            observers[i].listener.region_add = notice_add; observers[i].listener.region_del = notice_del;
            observers[i].listener.region_nop = i == 0 ? notice_keep : NULL;
            observers[i].listener.log_start = notice_log_begin; observers[i].listener.log_stop = notice_log_end;
            observers[i].listener.coalesced_io_add = notice_coalesced_add; observers[i].listener.coalesced_io_del = notice_coalesced_del;
            observers[i].listener.eventfd_add = notice_event_add; observers[i].listener.eventfd_del = notice_event_del;
        }
        memory_listener_register(&observers[i].listener, &spaces[i == 3]);
    }
    notice_region = &ram; notice_recording = true; notice_attributes_changing = true;
    memory_region_transaction_begin();
    memory_region_set_readonly(&ram, true);
    memory_region_set_nonvolatile(&ram, true);
    memory_region_set_unmergeable(&ram, true);
    memory_region_transaction_commit();
    notice_expect("b0b1b2b3d2d0a0a2c0c1c2c3");
    notice_attributes_changing = false;
    notice_mask_before = BIT(DIRTY_MEMORY_CODE); notice_mask_after = notice_mask_before | BIT(DIRTY_MEMORY_VGA);
    memory_region_set_log(&ram, true, DIRTY_MEMORY_VGA);
    notice_expect("b0b1b2b3n0s0s2c0c1c2c3");
    notice_mask_before = notice_mask_after; notice_mask_after = BIT(DIRTY_MEMORY_CODE);
    memory_region_set_log(&ram, false, DIRTY_MEMORY_VGA);
    notice_expect("b0b1b2b3n0t2t0c0c1c2c3");
    memory_region_transaction_begin(); memory_region_transaction_begin();
    memory_region_transaction_commit(); memory_region_transaction_commit();
    notice_expect("");
    notice_recording = false;
    memory_region_del_subregion(&top, &ram);
    memory_region_init_io(&device, NULL, &io, NULL, "notice-device", 0x1000);
    memory_region_set_readonly(&device, true); memory_region_set_nonvolatile(&device, true);
    memory_region_set_unmergeable(&device, true);
    memory_region_add_subregion(&top, 0x400, &device);
    notice_region = &device; notice_recording = true;
    memory_region_add_coalescing(&device, 0x20, 0x40); notice_expect("q0q2");
    memory_region_clear_coalescing(&device); notice_expect("x2x0");
    EventNotifier notifier;
    CHECK(event_notifier_init(&notifier, false) == 0);
    notice_notifier = &notifier; notice_event_address = 0x410; notice_event_width = 4;
    memory_region_add_eventfd(&device, 0x10, 4, true, 0x12345678, &notifier); notice_expect("e2e0");
    memory_region_del_eventfd(&device, 0x10, 4, true, 0x12345678, &notifier); notice_expect("f0f2");
    notice_event_width = 0; notice_event_address = 0x400;
    memory_region_add_eventfd(&device, 0, 0, true, 0x12345678, &notifier); notice_expect("e2e0");
    memory_region_add_eventfd(&device, 0x1000, 0, true, 0x12345678, &notifier); notice_expect("");
    memory_region_add_eventfd(&device, 0x1001, 0, true, 0x12345678, &notifier); notice_expect("");
    notice_event_address = 0x13ff;
    memory_region_add_eventfd(&device, 0xfff, 0, true, 0x12345678, &notifier); notice_expect("e2e0");
    CHECK(spaces[0].ioeventfd_nb == 2);
    memory_region_del_eventfd(&device, 0x1000, 0, true, 0x12345678, &notifier); notice_expect("");
    memory_region_del_eventfd(&device, 0x1001, 0, true, 0x12345678, &notifier); notice_expect("");
    notice_event_address = 0x400;
    memory_region_del_eventfd(&device, 0, 0, true, 0x12345678, &notifier); notice_expect("f0f2");
    notice_event_address = 0x13ff;
    memory_region_del_eventfd(&device, 0xfff, 0, true, 0x12345678, &notifier); notice_expect("f0f2");
    CHECK(spaces[0].ioeventfd_nb == 0);
    event_notifier_cleanup(&notifier);
    notice_recording = false;
    for (unsigned i = 0; i < 4; i++) { memory_listener_unregister(&observers[i].listener); }
    memory_region_del_subregion(&top, &device);
    address_space_destroy(&spaces[0]); address_space_destroy(&spaces[1]);
    fprintf(stdout, "memory support: spaces=2 sparse=1 mapping=1 logging=2 coalesced=2 eventfd=2 points=4\n");
}

static void memory_runtime_contracts(void)
{
    const char *names[] = { TYPE_MEMORY_REGION, TYPE_IOMMU_MEMORY_REGION, TYPE_RAM_DISCARD_MANAGER };
    const char *parents[] = { TYPE_OBJECT, TYPE_MEMORY_REGION, TYPE_INTERFACE };
    for (unsigned i = 0; i < G_N_ELEMENTS(names); i++) {
        ObjectClass *klass = object_class_by_name(names[i]);
        CHECK(klass && !strcmp(object_class_get_name(klass), names[i]));
        CHECK(!strcmp(object_class_get_name(object_class_get_parent(klass)), parents[i]));
        CHECK(object_class_is_abstract(klass) == (i != 0));
    }
    CHECK(object_class_dynamic_cast(object_class_by_name("lqemu-contract-discard"), TYPE_RAM_DISCARD_MANAGER));
    CHECK(!object_class_dynamic_cast(object_class_by_name(TYPE_MEMORY_REGION), TYPE_RAM_DISCARD_MANAGER));
    Object *instance = object_new(TYPE_MEMORY_REGION);
    CHECK(!strcmp(object_get_typename(instance), TYPE_MEMORY_REGION));
    CHECK(memory_region_get_alignment(MEMORY_REGION(instance)) == 0);
    CHECK(object_property_get_uint(instance, "size", &error_abort) == 0);
    object_unref(instance);

    static MemoryRegion top, target, aliases[2];
    static AddressSpace as;
    memory_region_init(&top, NULL, "runtime-contract-root", 0x4000);
    memory_region_init_io(&target, NULL, &io, NULL, "runtime-contract-target", 0x1000);
    memory_region_init_alias(&aliases[0], NULL, "runtime-contract-alias-0", &target, 0x80, 0x100);
    memory_region_init_alias(&aliases[1], NULL, "runtime-contract-alias-1", &aliases[0], 0x20, 0x40);
    CHECK(!memory_region_is_mapped(&target) && !memory_region_is_mapped(&aliases[0]) && !memory_region_is_mapped(&aliases[1]));
    memory_region_add_subregion(&top, 0x100, &aliases[1]);
    CHECK(memory_region_is_mapped(&target) && memory_region_is_mapped(&aliases[0]) && memory_region_is_mapped(&aliases[1]));
    CHECK(!memory_region_is_mapped(&top));
    address_space_init(&as, &top, "runtime-contract-space");
    CHECK(memory_region_present(&top, 0x100));
    memory_region_set_enabled(&aliases[1], false);
    CHECK(memory_region_is_mapped(&target) && memory_region_is_mapped(&aliases[0]) && memory_region_is_mapped(&aliases[1]));
    CHECK(!memory_region_present(&top, 0x100));
    memory_region_del_subregion(&top, &aliases[1]);
    CHECK(!memory_region_is_mapped(&target) && !memory_region_is_mapped(&aliases[0]) && !memory_region_is_mapped(&aliases[1]));
    memory_region_add_subregion(&top, 0x400, &target);
    CHECK(memory_region_is_mapped(&target) && !memory_region_is_mapped(&aliases[0]));
    CHECK(memory_region_present(&top, 0x400));
    memory_region_del_subregion(&top, &target);
    CHECK(!memory_region_is_mapped(&target) && !memory_region_present(&top, 0x400));
    address_space_destroy(&as);
    fprintf(stdout, "memory runtime: types=3 parents=3 abstract=3 instance=1 aliasDepth=2 disabled=1 direct=1 alignment=default\n");
}

int (*qemu_main)(void) = qemu_default_main;
int main(int argc, char **argv)
{
    qemu_init(argc, argv);
    small_graph(); wide_graph(); nested_graph(); publication_contracts(); update_contracts(); listener_contracts(); query_contracts(); eventfd_contracts(); coalesced_contracts(); graph_contracts(); region_state_contracts(); region_init_contracts(); region_builder_contracts(); address_space_contracts(); access_policy_contracts(); dispatch_value_contracts(); dispatch_guard_contracts();
    dirty_contracts();
    global_dirty_contracts();
    ram_service_contracts();
    iommu_contracts();
    discard_translation_contracts();
    memory_support_contracts();
    memory_runtime_contracts();
    fprintf(stdout, "memory topology contracts: %u checks %u snapshots digest=%016" PRIx64 "\n", checks, snapshots, digest);
    fprintf(stdout, "memory view readers: threads=4 iterations=%" PRIu64 "\n", parallel_iterations);
    fflush(stdout);
    qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
    return qemu_default_main();
}
