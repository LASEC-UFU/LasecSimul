/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/memory.h"
#include "../cpu/test/lqemu_test_cpu.h"
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); ++failures; } } while (0)
typedef struct Probe { uint32_t reads, writes, address, value, mask; uint64_t cycle; unsigned size; } Probe;
static uint32_t device_read(void *opaque, uint32_t address, unsigned size, uint64_t cycle, LqMmioResult *r) {
    Probe *p = opaque;
    ++p->reads; p->address = address; p->size = size; p->cycle = cycle;
    r->holds_until = cycle + 100;
    r->repeatable = true;
    return 0x12345678;
}
static void device_write(void *opaque, uint32_t address, uint32_t value, uint32_t mask, unsigned size,
                         uint64_t cycle, LqMmioResult *r) {
    Probe *p = opaque;
    ++p->writes; p->address = address; p->value = value; p->mask = mask; p->size = size; p->cycle = cycle;
    r->exit = true;
}
static void test_direct(void) {
    uint8_t ram[8192] = {0}, rom[4096] = {0};
    uint32_t value = 0;
    LqMemory *m = lq_memory_create();
    CHECK(m != NULL);
    CHECK(lq_memory_map_direct(m, 0x20000000, sizeof(ram), ram, LQ_ACCESS_READ | LQ_ACCESS_WRITE) == LQ_MEM_OK);
    CHECK(lq_memory_write(m, 0x20000ffe, 0x12345678, 4, 0, NULL) == LQ_MEM_OK);
    CHECK(ram[4094] == 0x78 && ram[4095] == 0x56 && ram[4096] == 0x34 && ram[4097] == 0x12);
    CHECK(lq_memory_read(m, 0x20000ffe, 4, 0, &value, NULL) == LQ_MEM_OK && value == 0x12345678);
    CHECK(lq_memory_host(m, 0x20000ffe, 4, LQ_ACCESS_READ) == ram + 4094);
    CHECK(lq_memory_host(m, 0x20000000, 4, LQ_ACCESS_EXEC) == NULL);
    CHECK(lq_memory_map_direct(m, 0x08000000, sizeof(rom), rom, LQ_ACCESS_READ | LQ_ACCESS_EXEC) == LQ_MEM_OK);
    CHECK(lq_memory_write(m, 0x08000000, 42, 4, 0, NULL) == LQ_MEM_DENIED && rom[0] == 0);
    CHECK(lq_memory_map_alias(m, 0, sizeof(rom), 0x08000000) == LQ_MEM_OK);
    rom[0] = 42;
    CHECK(lq_memory_read(m, 0, 1, 0, &value, NULL) == LQ_MEM_OK && value == 42);
    CHECK(lq_memory_host(m, 0, 4096, LQ_ACCESS_EXEC) == rom);
    CHECK(lq_memory_write(m, 0, 0, 1, 0, NULL) == LQ_MEM_DENIED);
    CHECK(lq_memory_map_alias(m, 0x10000000, 4096, 0x30000000) == LQ_MEM_UNMAPPED);
    CHECK(lq_memory_map_direct(m, 0x20000000, 8192, ram, 3) == LQ_MEM_CONFLICT);
    CHECK(lq_memory_map_direct(m, 1, 4096, ram, 3) == LQ_MEM_ARGUMENT);
    CHECK(lq_memory_map_direct(m, 0xfffff000, 8192, ram, 3) == LQ_MEM_ARGUMENT);
    CHECK(lq_memory_read(m, 0xffffffff, 4, 0, &value, NULL) == LQ_MEM_ARGUMENT);
    CHECK(lq_memory_read(m, 0x30000000, 4, 0, &value, NULL) == LQ_MEM_UNMAPPED);
    CHECK(lq_memory_map_bitband(m, 0x22000000, 0x20000000, 0x100000) == LQ_MEM_OK);
    ram[0] = 0xaa;
    CHECK(lq_memory_read(m, 0x22000004, 4, 0, &value, NULL) == LQ_MEM_OK && value == 1);
    CHECK(lq_memory_write(m, 0x22000000, 1, 4, 0, NULL) == LQ_MEM_OK && ram[0] == 0xab);
    CHECK(lq_memory_write(m, 0x22000004, 0, 4, 0, NULL) == LQ_MEM_OK && ram[0] == 0xa9);
    CHECK(lq_memory_read(m, 0x22000001, 4, 0, &value, NULL) == LQ_MEM_ALIGNMENT);
    CHECK(lq_memory_read(m, 0x22000000, 1, 0, &value, NULL) == LQ_MEM_ALIGNMENT);
    CHECK(lq_memory_map_direct(m, 0x22000000, 4096, rom, 1) == LQ_MEM_CONFLICT);
    CHECK(lq_memory_host(m, 0x22000000, 4, 1) == NULL);
    lq_memory_destroy(m);
}
static void test_mmio(void) {
    LqMemory *m = lq_memory_create();
    Probe probe = {0};
    const LqMmioDevice device = {0x40000000, 0x100, &probe, device_read, device_write};
    const LqMmioDevice neighbor = {0x40000400, 0x100, &probe, device_read, device_write};
    const LqMmioDevice overlap = {0x3fffffff, 2, &probe, device_read, device_write};
    uint32_t value = 0;
    LqMmioResult result = {0};
    CHECK(lq_memory_map_device(m, &device) == LQ_MEM_OK);
    CHECK(lq_memory_map_device(m, &neighbor) == LQ_MEM_OK);
    CHECK(lq_memory_map_device(m, &overlap) == LQ_MEM_CONFLICT);
    CHECK(lq_memory_read(m, 0x3fffffff, 1, 0, &value, &result) == LQ_MEM_UNMAPPED); // mapping was atomic
    CHECK(lq_memory_read(m, 0x40000000, 4, 51, &value, &result) == LQ_MEM_OK && value == 0x12345678);
    CHECK(probe.reads == 1 && probe.cycle == 51 && result.holds_until == 151 && result.repeatable);
    CHECK(lq_memory_write(m, 0x40000004, 0xaabbccdd, 4, 71, &result) == LQ_MEM_OK);
    CHECK(probe.writes == 1 && probe.value == 0xaabbccdd && probe.mask == UINT32_MAX && probe.cycle == 71 && result.exit);
    CHECK(lq_memory_read(m, 0x400000ff, 2, 0, &value, NULL) == LQ_MEM_ALIGNMENT);
    CHECK(lq_memory_read(m, 0x40000100, 1, 0, &value, NULL) == LQ_MEM_UNMAPPED);
    CHECK(lq_memory_map_bitband(m, 0x42000000, 0x40000000, 0x100000) == LQ_MEM_OK);
    uint32_t before = probe.reads;
    CHECK(lq_memory_write(m, 0x4200000c, 0, 4, 81, &result) == LQ_MEM_OK);
    CHECK(probe.reads == before && probe.mask == 8 && probe.value == 0 && probe.size == 1 && probe.cycle == 81);
    CHECK(lq_memory_read(m, 0x4200000c, 4, 82, &value, &result) == LQ_MEM_OK && value == 1);
    LqRegister reg = {0x40000010, 0x100f0, 0x100f0, 0xffff, 0xf0, 0xf00, 0x10000, 32, 3};
    CHECK(lq_memory_map_register(m, &reg) == LQ_MEM_OK);
    CHECK(lq_memory_write(m, reg.address, 0xf51, 4, 0, NULL) == LQ_MEM_OK && reg.value == 0x10fa1);
    CHECK(lq_memory_read(m, reg.address + 2, 1, 0, &value, NULL) == LQ_MEM_OK && value == 1 && reg.value == 0xfa1);
    CHECK(lq_memory_write(m, reg.address, 0x20, 1, 0, NULL) == LQ_MEM_OK && reg.value == 0xf80);
    before = probe.reads;
    CHECK(lq_memory_write(m, 0x42000000 + 0x10 * 32 + 7 * 4, 1, 4, 0, NULL) == LQ_MEM_OK && reg.value == 0xf00);
    CHECK(probe.reads == before);
    lq_register_reset(&reg);
    CHECK(reg.value == 0x100f0);
    CHECK(lq_memory_map_register(m, &reg) == LQ_MEM_CONFLICT);
    LqRegister invalid = reg;
    invalid.address = 0x40000020;
    invalid.w1s = invalid.w1c;
    CHECK(lq_memory_map_register(m, &invalid) == LQ_MEM_ARGUMENT);
    CHECK(lq_memory_host(m, device.base, 4, 1) == NULL);
    lq_memory_destroy(m);
}
static uint32_t cpu_read(void *opaque, uint32_t a, unsigned size, uint64_t cycle, LqMmioResult *r) {
    uint32_t value = 0;
    CHECK(lq_memory_read(opaque, a, size, cycle, &value, r) == LQ_MEM_OK);
    return value;
}
static void cpu_write(void *opaque, uint32_t a, uint32_t value, unsigned size, uint64_t cycle, LqMmioResult *r) {
    CHECK(lq_memory_write(opaque, a, value, size, cycle, r) == LQ_MEM_OK);
}
static void test_cpu_boundary(void) {
    LqMemory *m = lq_memory_create();
    Probe probe = {0};
    const LqMmioDevice device = {0x40000000, 4096, &probe, device_read, device_write};
    CHECK(lq_memory_map_device(m, &device) == LQ_MEM_OK);
    LqCpuHost host = {m, cpu_read, cpu_write};
    const LqCpuEngine *e = lq_cpu_engine("test");
    LqCpu *cpu = e->create("test", &host);
    CHECK(cpu != NULL);
    CHECK(e->map(cpu, device.base, device.size, NULL, 3) == 0);
    const LqTestOp program[] = {{LQ_TEST_WORK, 10, 0, 0}, {LQ_TEST_READ, device.base, 0, 3},
                               {LQ_TEST_WRITE, device.base, 55, 2}, {LQ_TEST_WORK, 100, 0, 0}};
    lq_test_cpu_program(cpu, program, 4);
    LqRunResult run = e->run(cpu, 13);
    CHECK(run.cycles == 13 && probe.reads == 1 && probe.cycle == 12);
    CHECK(e->get_reg(cpu, 0) == 0x12345678);
    run = e->run(cpu, 200);
    CHECK(run.stop == LQ_STOP_EXIT && run.cycles == 2 && probe.cycle == 14 && probe.value == 55);
    e->destroy(cpu);
    lq_memory_destroy(m);
}
static void test_device_detach(void) {
    LqMemory *memory = lq_memory_create();
    Probe probe = {0};
    LqMmioDevice device = {0x40000ff0, 32, NULL, NULL, NULL};
    const LqMmioDevice neighbor = {0x40001010, 4, &probe, device_read, device_write};
    LqRegister reg = {.address = 0x40001000, .value = 0xabcdef12, .width = 32, .access = 3, .writable = UINT32_MAX};
    CHECK(lq_memory_map_device(memory, &device) == LQ_MEM_OK);
    CHECK(lq_memory_map_device(memory, &neighbor) == LQ_MEM_OK);
    CHECK(lq_memory_map_register(memory, &reg) == LQ_MEM_OK);
    LqMmioDevice copy = device;
    CHECK(lq_memory_unmap_device(memory, &copy) == LQ_MEM_UNMAPPED);
    device.size = 36; /* A failed whole-range removal must preserve every byte. */
    CHECK(lq_memory_unmap_device(memory, &device) == LQ_MEM_UNMAPPED);
    device.size = 32;
    uint32_t value;
    CHECK(lq_memory_read(memory, reg.address, 4, 0, &value, NULL) == LQ_MEM_OK && value == 0xabcdef12);
    CHECK(lq_memory_unmap_device(memory, &device) == LQ_MEM_OK);
    CHECK(lq_memory_read(memory, reg.address, 4, 0, &value, NULL) == LQ_MEM_UNMAPPED);
    CHECK(lq_memory_read(memory, neighbor.base, 4, 0, &value, NULL) == LQ_MEM_OK && value == 0x12345678);
    CHECK(lq_memory_map_device(memory, &device) == LQ_MEM_OK);
    LqRegister replacement = reg;
    replacement.value = 5;
    CHECK(lq_memory_map_register(memory, &replacement) == LQ_MEM_OK);
    CHECK(lq_memory_read(memory, reg.address, 4, 0, &value, NULL) == LQ_MEM_OK && value == 5);
    CHECK(lq_memory_unmap_device(memory, &device) == LQ_MEM_OK);
    CHECK(lq_memory_unmap_device(memory, &device) == LQ_MEM_UNMAPPED);
    lq_memory_destroy(memory);
}
int main(void) {
    {
        uint8_t ram[8192] = {0};
        uint8_t rom[4096] = {0};
        LqMemory *memory = lq_memory_create();
        Probe probe = {0};
        LqMmioDevice device = {0x40000000, 32, &probe, device_read, device_write};
        LqRegister reg = {.address = 0x40000010, .value = 0xff, .read_clear = 0xff, .width = 32, .access = 1};
        CHECK(lq_memory_map_direct(memory, 0x20000000, sizeof(ram), ram, 3) == LQ_MEM_OK);
        CHECK(lq_memory_map_direct(memory, 0x08000000, sizeof(rom), rom, 5) == LQ_MEM_OK);
        CHECK(lq_memory_map_device(memory, &device) == LQ_MEM_OK);
        CHECK(lq_memory_map_register(memory, &reg) == LQ_MEM_OK);
        CHECK(lq_memory_map_bitband(memory, 0x22000000, 0x20000000, sizeof(ram)) == LQ_MEM_OK);
        void *host = (void *)1;
        CHECK(lq_memory_translate(memory, 0x20000fff, 2, 3, &host) == LQ_MEM_OK && host == ram + 4095);
        CHECK(lq_memory_translate(memory, 0x20000000, 4, 4, &host) == LQ_MEM_DENIED && host == NULL);
        CHECK(lq_memory_translate(memory, 0x08000000, 4, 5, &host) == LQ_MEM_OK && host == rom);
        CHECK(lq_memory_translate(memory, 0x08000000, 4, 2, &host) == LQ_MEM_DENIED && host == NULL);
        CHECK(lq_memory_translate(memory, 0x40000000, 4, 3, &host) == LQ_MEM_OK && host == NULL);
        CHECK(probe.reads == 0 && probe.writes == 0);
        CHECK(lq_memory_translate(memory, 0x40000000, 4, 4, &host) == LQ_MEM_DENIED);
        LqRegister byte = {.address = device.base + 2, .width = 8, .access = 1};
        CHECK(lq_memory_map_register(memory, &byte) == LQ_MEM_OK);
        CHECK(lq_memory_translate(memory, device.base, 4, 1, &host) == LQ_MEM_UNMAPPED);
        CHECK(lq_memory_translate(memory, reg.address, 4, 1, &host) == LQ_MEM_OK && host == NULL && reg.value == 0xff);
        CHECK(lq_memory_translate(memory, reg.address, 4, 2, &host) == LQ_MEM_DENIED);
        CHECK(lq_memory_translate(memory, reg.address - 2, 4, 1, &host) == LQ_MEM_ALIGNMENT);
        CHECK(lq_memory_translate(memory, 0x22000000, 4, 3, &host) == LQ_MEM_OK && host == NULL);
        CHECK(lq_memory_translate(memory, 0x22000000, 1, 1, &host) == LQ_MEM_ALIGNMENT);
        CHECK(lq_memory_write(memory, 0x22000000, 3, 4, 0, NULL) == LQ_MEM_OK && (ram[0] & 1));
        CHECK(lq_memory_write(memory, 0x22000000, 2, 4, 0, NULL) == LQ_MEM_OK && !(ram[0] & 1));
        CHECK(lq_memory_translate(memory, UINT32_MAX, 2, 1, &host) == LQ_MEM_ARGUMENT);
        CHECK(lq_memory_translate(memory, 0x50000000, 4, 1, &host) == LQ_MEM_UNMAPPED);
        lq_memory_destroy(memory);
    }
    test_device_detach();
    test_direct(); test_mmio(); test_cpu_boundary();
    printf("memory: %d failures\n", failures);
    return failures ? 1 : 0;
}
