/* First real TCG MMIO path into the MCU bus, scoped to STM32F405 DBGMCU.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/register_bank.h"
#include "lqemu/chip_memory.h"
#include "lqemu-chip-image.inc"
static LqChipMemory *lq_storage;
static bool lq_storage_tlb;
static uint64_t lq_tlb_fills;
static uint32_t lq_tlb_regions;
static bool lq_storage_bitband;
static uint64_t lq_bitband_reads, lq_bitband_writes;
static MemoryRegion *lq_storage_sram;
static uint32_t lq_storage_sram_base, lq_storage_sram_size;
bool lqemu_sram_bitband(uint32_t target_base, hwaddr offset, uint64_t *value,
                        unsigned size, bool write, MemTxResult *result)
{
    if (!lq_storage_bitband || !lq_storage || target_base != 0x20000000 || size != 4 || offset % 4) return false;
    if (offset >= 0x02000000) { *result = MEMTX_DECODE_ERROR; return true; }
    uint32_t word = *value;
    LqMemStatus status = write ?
        lq_memory_write(lq_chip_memory_bus(lq_storage), 0x22000000 + offset, word, 4, 0, NULL) :
        lq_memory_read(lq_chip_memory_bus(lq_storage), 0x22000000 + offset, 4, 0, &word, NULL);
    if (write && status == LQ_MEM_OK) {
        uint32_t target = 0x20000000 + offset / 32;
        if (!lq_storage_sram || target < lq_storage_sram_base || target - lq_storage_sram_base >= lq_storage_sram_size) abort();
        ram_addr_t ram = memory_region_get_ram_addr(lq_storage_sram) + target - lq_storage_sram_base;
        /* The owned bus performs the masked write, but translated-code and
         * RAMBlock dirty tracking still belong to QEMU. Do not leave cached
         * instructions alive after a bit-band store to executable SRAM. */
        if (!cpu_physical_memory_get_dirty_flag(ram, DIRTY_MEMORY_CODE)) tb_invalidate_phys_range(ram, ram);
        /* Mark ordinary dirty clients without marking surviving translated
         * code on the same page as already dirty (which would bypass the
         * next regular CPU store's invalidation). */
        unsigned dirty = memory_region_get_dirty_log_mask(lq_storage_sram) & ~(1u << DIRTY_MEMORY_CODE);
        cpu_physical_memory_set_dirty_range(ram, 1, dirty);
    }
    if (write) ++lq_bitband_writes; else { ++lq_bitband_reads; *value = word; }
    *result = status == LQ_MEM_OK ? MEMTX_OK : status == LQ_MEM_UNMAPPED ? MEMTX_DECODE_ERROR : MEMTX_ACCESS_ERROR;
    return true;
}
uintptr_t lqemu_storage_tlb_host(hwaddr physical, size_t bytes, uintptr_t legacy_host)
{
    if (!lq_storage_tlb || !lq_storage || physical > UINT32_MAX) return legacy_host;
    for (uint32_t i = 0; i < lq_chip_memory_count(lq_storage); ++i) {
        const LqChipMemoryRegion *region = lq_chip_memory_region(lq_storage, i);
        if (physical < region->base || physical >= (uint64_t)region->base + region->size) continue;
        void *host = NULL;
        LqMemStatus status = lq_memory_translate(lq_chip_memory_bus(lq_storage), physical, bytes, LQ_ACCESS_READ, &host);
        /* Transitional cross-check: dirty-code tracking, ROM store policy and
         * watchpoints still use QEMU's RAMBlock metadata. Never pair that
         * metadata with a different allocation or a partial owned mapping. */
        if (status != LQ_MEM_OK || !host || (uintptr_t)host != legacy_host) {
            fprintf(stderr, "[LQEMU] owned TLB backing mismatch physical=0x%" HWADDR_PRIx " bytes=%zu\n", physical, bytes);
            abort();
        }
        ++lq_tlb_fills;
        if (i < 32) lq_tlb_regions |= 1u << i;
        return (uintptr_t)host;
    }
    return legacy_host;
}
bool lqemu_storage_map(MemoryRegion *address_space, Object *owner,
                        const LqStorageBinding *bindings, unsigned count)
{
    const char *flag = getenv("LASECSIMUL_LQEMU_STORAGE");
    if (!flag || strcmp(flag, "owned")) return false;
    LqChipView view;
    if (!lq_chip_open(&view, lq_chip_image, sizeof(lq_chip_image))) abort();
    if (lq_storage || count != lq_chip_count(&view, LQ_CHIP_MEMORY)) abort();
    g_autofree MemoryRegion **mapped = g_new0(MemoryRegion *, count);
    /* Resolve every semantic binding before installing any region. Addresses,
     * lengths and alias targets come only from the descriptor. */
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *record = lq_chip_record(&view, LQ_CHIP_MEMORY, i);
        const char *name = lq_chip_string(&view, lq_chip_word(record, 0));
        for (unsigned j = 0; j < count; ++j) {
            if (strcmp(name, bindings[j].name)) continue;
            if (mapped[i] || !bindings[j].region) abort();
            mapped[i] = bindings[j].region;
        }
        if (!mapped[i]) abort();
        for (uint32_t j = 0; j < i; ++j) if (mapped[i] == mapped[j]) abort();
        /* The retained F405 ROM identity filler writes these fields. */
        if ((!strcmp(name, "system") && lq_chip_word(record, 2) < 0x7a30) ||
            (!strcmp(name, "options") && lq_chip_word(record, 2) < 10)) abort();
    }
    lq_storage = lq_chip_memory_create(&view);
    if (!lq_storage) abort();
    flag = getenv("LASECSIMUL_LQEMU_BITBAND");
    lq_storage_bitband = flag && !strcmp(flag, "owned");
    if (lq_storage_bitband) {
        if (lq_memory_map_bitband(lq_chip_memory_bus(lq_storage), 0x22000000, 0x20000000, 0x100000) != LQ_MEM_OK) abort();
        fprintf(stderr, "[LQEMU] bitband=owned SRAM aligned words; peripheral/subword legacy\n");
    }
    flag = getenv("LASECSIMUL_LQEMU_TLB");
    lq_storage_tlb = flag && !strcmp(flag, "owned");
    if (lq_storage_tlb) fprintf(stderr, "[LQEMU] tlb=owned physical backing; RAMBlock metadata retained\n");
    for (uint32_t i = 0; i < lq_chip_count(&view, LQ_CHIP_MEMORY); ++i) {
        const uint8_t *record = lq_chip_record(&view, LQ_CHIP_MEMORY, i);
        const LqChipMemoryRegion *region = lq_chip_memory_region(lq_storage, i);
        if (region->kind == 4) continue;
        g_autofree char *name = g_strdup_printf("LQEMU.%s", lq_chip_string(&view, lq_chip_word(record, 0)));
        memory_region_init_ram_ptr(mapped[i], owner, name, region->size, region->host);
        memory_region_set_readonly(mapped[i], !(region->access & LQ_ACCESS_WRITE));
        if (!strcmp(lq_chip_string(&view, lq_chip_word(record, 0)), "sram")) {
            lq_storage_sram = mapped[i];
            lq_storage_sram_base = region->base;
            lq_storage_sram_size = region->size;
        }
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *record = lq_chip_record(&view, LQ_CHIP_MEMORY, i);
        const LqChipMemoryRegion *region = lq_chip_memory_region(lq_storage, i);
        const char *name = lq_chip_string(&view, lq_chip_word(record, 0));
        if (region->kind == 4) {
            g_autofree char *alias_name = g_strdup_printf("LQEMU.%s", name);
            uint32_t target = lq_chip_word(record, 5);
            memory_region_init_alias(mapped[i], owner, alias_name, mapped[target], 0, region->size);
            fprintf(stderr, "[LQEMU] storage alias=%s target=%s\n", name,
                    lq_chip_string(&view, lq_chip_word(lq_chip_record(&view, LQ_CHIP_MEMORY, target), 0)));
        }
        memory_region_add_subregion(address_space, region->base, mapped[i]);
        fprintf(stderr, "[LQEMU] storage=owned region=%s base=0x%08x bytes=%u\n", name, region->base, region->size);
    }
    return true;
}
static struct {
    LqMemory *bus;
    LqRegisterBank *bank;
    uint32_t base;
    MemoryRegion *region;
    uint64_t cpu_reads, cpu_writes, last_cycle;
    bool generic;
} lq_bus;

bool lqemu_mmio_attach_dbgmcu(MemoryRegion *region)
{
    const char *flag = getenv("LASECSIMUL_LQEMU_MEMORY");
    if (!flag || strcmp(flag, "owned")) return false;
    assert(!lq_bus.bus && !lq_bus.region);
    LqChipView descriptor;
    if (!lq_chip_open(&descriptor, lq_chip_image, sizeof(lq_chip_image))) abort();
    lq_bus.bank = lq_storage ? lq_register_bank_attach(lq_chip_memory_bus(lq_storage), &descriptor, "DBGMCU") :
                             lq_register_bank_create(&descriptor, "DBGMCU");
    lq_bus.bus = lq_register_bank_memory(lq_bus.bank);
    lq_bus.base = lq_register_bank_base(lq_bus.bank);
    if (!lq_bus.bus) {
        fprintf(stderr, "[LQEMU] owned MMIO initialization failed\n");
        abort();
    }
    lq_bus.region = region;
    flag = getenv("LASECSIMUL_LQEMU_MMIO_GENERIC");
    lq_bus.generic = flag && !strcmp(flag, "1");
    fprintf(stderr, "[LQEMU] memory=owned DBGMCU mapped generic=%d descriptor=%s descriptor_format=%u\n", lq_bus.generic, lq_chip_name(&descriptor), descriptor.version);
    if (lq_storage) fprintf(stderr, "[LQEMU] owned physical bus shared: storage and DBGMCU\n");
    return true;
}
bool lqemu_mmio_owns(const MemoryRegion *region)
{
    return region && lq_bus.bus && region == lq_bus.region;
}
bool lqemu_mmio_force_generic(const MemoryRegion *region)
{
    return lq_bus.generic && lqemu_mmio_owns(region);
}
static MemTxResult lq_bus_access(hwaddr offset, uint64_t *value, MemOp op, uint64_t cycle, bool write)
{
    unsigned size = 1u << (op & MO_SIZE);
    if (!lq_bus.bus || size > 8 || offset >= 16 || size > 16 - offset || offset % size) return MEMTX_ACCESS_ERROR;
    uint64_t data = *value;
    /* The MCU bus is little endian; the TCG helper may request BE byte order. */
    bool reverse = (op & MO_BSWAP) == MO_BE;
    if (write && reverse) {
        data = 0;
        for (unsigned i = 0; i < size; ++i) data |= ((*value >> (i * 8)) & 255) << ((size - 1 - i) * 8);
    }
    uint64_t read = 0;
    for (unsigned at = 0; at < size; at += 4) {
        unsigned width = MIN(size, 4u);
        uint32_t word = (uint32_t)(data >> (at * 8));
        LqMemStatus status = write ?
            lq_memory_write(lq_bus.bus, lq_bus.base + offset + at, word, width, cycle, NULL) :
            lq_memory_read(lq_bus.bus, lq_bus.base + offset + at, width, cycle, &word, NULL);
        if (status != LQ_MEM_OK) return MEMTX_ACCESS_ERROR;
        if (!write) read |= (uint64_t)word << (at * 8);
    }
    if (!write) {
        *value = read;
        if (reverse) {
            *value = 0;
            for (unsigned i = 0; i < size; ++i) *value |= ((read >> (i * 8)) & 255) << ((size - 1 - i) * 8);
        }
    }
    if (cycle != UINT64_MAX) {
        if (write) ++lq_bus.cpu_writes; else ++lq_bus.cpu_reads;
        lq_bus.last_cycle = cycle;
    }
    return MEMTX_OK;
}
MemTxResult lqemu_mmio_read(hwaddr offset, uint64_t *value, MemOp op, uint64_t cycle)
{
    *value = 0;
    return lq_bus_access(offset, value, op, cycle, false);
}
MemTxResult lqemu_mmio_write(hwaddr offset, uint64_t value, MemOp op, uint64_t cycle)
{
    return lq_bus_access(offset, &value, op, cycle, true);
}
int lqemu_mmio_debug(CPUState *cpu, hwaddr address, uint8_t *bytes, int length, bool write)
{
    const hwaddr base = lq_bus.base;
    if (!lq_bus.bus || !cpu || cpu->cpu_index != 0 || address < base || address >= base + 16) return -2;
    if (length < 0 || (unsigned)length > base + 16 - address) return -1;
    if (write) memory_region_devices_changed();
    for (int at = 0; at < length;) {
        unsigned width = 1;
        while (width < 4 && !((address + at) % (width * 2)) && (unsigned)(length - at) >= width * 2) width *= 2;
        uint64_t value = 0;
        if (write) for (unsigned i = 0; i < width; ++i) value |= (uint64_t)bytes[at + i] << (8 * i);
        MemTxResult result = write ? lqemu_mmio_write(address + at - base, value, ctz32(width) | MO_LE, UINT64_MAX) :
                                   lqemu_mmio_read(address + at - base, &value, ctz32(width) | MO_LE, UINT64_MAX);
        if (result != MEMTX_OK) return -1;
        if (!write) for (unsigned i = 0; i < width; ++i) bytes[at + i] = value >> (8 * i);
        at += width;
    }
    return 0;
}
void lqemu_mmio_shutdown(void)
{
    /* QEMU RAMBlocks and device pointers still reference these bytes. Keep
     * backing alive until their ownership can be retired, not merely vCPU exit. */
    if (lq_storage) fprintf(stderr, "[LQEMU] owned storage retained: RAMBlock/device teardown pending\n");
    if (lq_storage_tlb) fprintf(stderr, "[LQEMU] owned TLB fills=%" PRIu64 " regions=0x%08x\n", lq_tlb_fills, lq_tlb_regions);
    if (lq_storage_bitband) fprintf(stderr, "[LQEMU] owned SRAM bitband reads=%" PRIu64 " writes=%" PRIu64 "\n", lq_bitband_reads, lq_bitband_writes);
    if (!lq_bus.bus) return;
    lq_register_bank_destroy(lq_bus.bank);
    lq_bus.bank = NULL;
    lq_bus.bus = NULL;
    lq_bus.region = NULL;
    fprintf(stderr, "[LQEMU] owned MMIO released cpu_reads=%" PRIu64 " cpu_writes=%" PRIu64 " last_cycle=%" PRIu64 "\n",
            lq_bus.cpu_reads, lq_bus.cpu_writes, lq_bus.last_cycle);
}
