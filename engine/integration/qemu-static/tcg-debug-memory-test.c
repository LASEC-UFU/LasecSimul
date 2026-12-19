/* Debug memory boundaries and translated-code coherency on real Cortex-M.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "exec/cpu-common.h"
#include "qapi/error.h"
#include "qemu/main-loop.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "prepared_run.h"
#include "debug_memory.h"

#define DATA 0x60000000u
#define CODE 0x20001000u
static MemoryRegion ram_a, ram_b, io, rom, romd, device_ram, alias;
static uint8_t device_bytes[0x1000];
static unsigned checks, reads, writes, phase, calls, refusals;
static bool done, validated, patched;
static int control;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "TCG debug memory check %d: %s\n", __LINE__, #x); abort(); } ++checks; } while (0)
int __real_tcg_cpu_exec(CPUState *cpu);
int __wrap_tcg_cpu_exec(CPUState *cpu);
int __real_lq_tcg_arm_debug_memory(CPUState *cpu, uint32_t address, void *buffer, size_t length, bool write);
int __wrap_lq_tcg_arm_debug_memory(CPUState *cpu, uint32_t address, void *buffer, size_t length, bool write);

/* Faults are local to the executable fixture, never to the adapter. */
int __wrap_lq_tcg_arm_debug_memory(CPUState *cpu, uint32_t address, void *buffer, size_t length, bool write)
{
    if (control && cpu && current_cpu == cpu && qemu_cpu_is_self(cpu) && bql_locked() && !qatomic_read(&cpu->running)) {
        if (address == DATA + 0x1ff0 && ((control == 1 && !write) || (control == 2 && write))) {
            int result = cpu_memory_rw_debug(cpu, address, buffer, length, write);
            printf("TCG debug bypass: write=%d result=%d reads=%u writes=%u tail=%u\n",
                   write, result, reads, writes, ((uint8_t *)memory_region_get_ram_ptr(&ram_b))[0xff0]);
            fflush(stdout);
            return result;
        }
        if (control == 3 && address == CODE && write) {
            hwaddr offset, extent = length;
            MemoryRegion *region = address_space_translate(cpu_get_address_space(cpu, 0), address,
                &offset, &extent, true, MEMTXATTRS_UNSPECIFIED);
            CHECK(memory_region_is_ram(region) && extent == length);
            memcpy((uint8_t *)memory_region_get_ram_ptr(region) + offset, buffer, length);
            puts("TCG debug patch control: raw backing changed without invalidation"); fflush(stdout);
            return 0;
        }
    }
    return __real_lq_tcg_arm_debug_memory(cpu, address, buffer, length, write);
}

static uint64_t read_io(void *opaque, hwaddr address, unsigned size)
{
    ++reads;
    return 0x12345678;
}
static void write_io(void *opaque, hwaddr address, uint64_t value, unsigned size)
{
    ++writes;
}
static const MemoryRegionOps ops = {.read=read_io, .write=write_io, .endianness=DEVICE_LITTLE_ENDIAN};

static void refused(CPUState *cpu, uint32_t address, size_t length)
{
    uint8_t bytes[32], before[32];
    CHECK(length <= sizeof(bytes));
    memset(bytes, 0x9b, sizeof(bytes)); memcpy(before, bytes, sizeof(bytes));
    CHECK(lq_tcg_arm_debug_memory(cpu, address, bytes, length, false) < 0);
    CHECK(!memcmp(bytes, before, sizeof(bytes)));
    CHECK(lq_tcg_arm_debug_memory(cpu, address, bytes, length, true) < 0);
    CHECK(!reads && !writes);
    ++refusals;
}

static void boundaries(CPUState *cpu)
{
    uint8_t bytes[32], expected[32];
    uint8_t *a = memory_region_get_ram_ptr(&ram_a), *b = memory_region_get_ram_ptr(&ram_b);
    memset(a, 0x11, 0x1000); memset(b, 0x22, 0x1000);
    memset(bytes, 0, sizeof(bytes));
    CHECK(lq_tcg_arm_debug_memory(cpu, DATA + 0xff0, bytes, sizeof(bytes), false) == 0);
    for (unsigned i=0; i<sizeof(bytes); ++i) CHECK(bytes[i] == (i<16 ? 0x11 : 0x22));
    for (unsigned i=0; i<sizeof(bytes); ++i) expected[i] = i;
    CHECK(lq_tcg_arm_debug_memory(cpu, DATA + 0xff0, expected, sizeof(expected), true) == 0);
    CHECK(!memcmp(a + 0xff0, expected, 16) && !memcmp(b, expected + 16, 16));
    CHECK(lq_tcg_arm_debug_memory(cpu, 0x61000000, bytes, 16, false) == 0);
    CHECK(!memcmp(bytes, a, 16));
    CHECK(lq_tcg_arm_debug_memory(cpu, 0x61000000, expected, 16, true) == 0);
    CHECK(!memcmp(a, expected, 16));
    uint8_t tail[16]; memcpy(tail, b + 0xff0, sizeof(tail));
    refused(cpu, DATA + 0x1ff0, 32); /* RAM followed by MMIO */
    CHECK(!memcmp(tail, b + 0xff0, sizeof(tail)));
    refused(cpu, DATA + 0x2000, 4);
    refused(cpu, DATA + 0x3000, 4); /* unmapped hole */
    refused(cpu, DATA + 0x5000, 4); /* RAM device */
    refused(cpu, 0xe000e100, 4); /* private NVIC register */
    refused(cpu, UINT32_MAX - 1, 4);
    CHECK(lq_tcg_arm_debug_memory(cpu, DATA, NULL, 1, false) == -EINVAL);
    CHECK(lq_tcg_arm_debug_memory(cpu, UINT32_MAX, NULL, 0, false) == 0);
    CHECK(lq_tcg_arm_debug_memory(cpu, DATA, bytes, SIZE_MAX, false) == -EINVAL);
    CHECK(lq_tcg_arm_debug_memory(cpu, DATA, bytes, SIZE_MAX, true) == -EINVAL);
    CHECK(lq_tcg_arm_debug_memory(cpu, DATA + 0x4000, expected, 16, true) == 0);
    CHECK(lq_tcg_arm_debug_memory(cpu, DATA + 0x4000, bytes, 16, false) == 0);
    CHECK(!memcmp(bytes, expected, 16)); /* debugger may program ROM */
    CHECK(lq_tcg_arm_debug_memory(cpu, DATA + 0x6000, expected, 16, true) == 0);
    CHECK(lq_tcg_arm_debug_memory(cpu, DATA + 0x6000, bytes, 16, false) == 0);
    CHECK(!memcmp(bytes, expected, 16) && !reads && !writes);
    memory_region_rom_device_set_romd(&romd, false);
    refused(cpu, DATA + 0x6000, 4);
    CHECK(!memcmp(memory_region_get_ram_ptr(&romd), expected, 16));
    memory_region_rom_device_set_romd(&romd, true);
    puts("TCG debug boundaries: RAM aliases ROM ROMD accepted; partial MMIO/hole/device/NVIC/overflow refused; callbacks=0");
}

int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if (done) return EXCP_INTERRUPT;
    CHECK(++calls < 1000);
    CPUARMState *env = &ARM_CPU(cpu)->env;
    bql_lock();
    if (!validated) {
        boundaries(cpu);
        validated = true;
        printf("TCG debug setup: exit_request=%d\n", qatomic_read(&cpu->exit_request));
    }
    if (phase == 1 && !patched) {
        static const uint8_t replacement[] = {0x07, 0x20};
        CHECK(lq_tcg_arm_debug_memory(cpu, CODE, (void *)replacement, sizeof(replacement), true) == 0);
        env->regs[15] = CODE;
        patched = true;
    }
    bql_unlock();
    uint8_t untouched = 0x5a;
    CHECK(lq_tcg_arm_debug_memory(cpu, CODE, &untouched, 1, false) == -EINVAL && untouched == 0x5a);
    LqTcgPreparedResult result;
    CHECK(lq_tcg_run_prepared(cpu, 2, __real_tcg_cpu_exec, &result));
    if (result.slots != 2) {
        printf("TCG debug retry: phase=%u slots=%" PRIu64 " exception=%d\n", phase, result.slots, result.exception);
        return result.exception;
    }
    if (phase == 1) printf("TCG debug translated patch: observed_r0=%u pc=%u\n", env->regs[0], env->regs[15]);
    CHECK(env->regs[15] == CODE + 2 && env->regs[0] == (phase ? 7 : 1));
    if (++phase == 2) {
        done = true;
        CHECK(!reads && !writes);
        qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
    }
    fflush(stdout);
    return result.exception;
}
int qemu_default_main(void)
{
    int status = qemu_main_loop(); qemu_cleanup(status);
    CHECK(done && !reads && !writes);
    printf("TCG debug memory: checks=%u refusals=%u callbacks=0 old_r0=1 patched_r0=7\n", checks, refusals);
    return status;
}
int (*qemu_main)(void) = qemu_default_main;
int main(int argc, char **argv)
{
    qemu_init(argc, argv);
    const char *mode = getenv("LQEMU_TCG_DEBUG_CONTROL");
    control = mode && !strcmp(mode, "read-bypass") ? 1 : mode && !strcmp(mode, "write-bypass") ? 2 : mode && !strcmp(mode, "no-invalidation") ? 3 : 0;
    CHECK(first_cpu && !CPU_NEXT(first_cpu));
    uint8_t unchanged=0xa5;
    CHECK(lq_tcg_arm_debug_memory(first_cpu, DATA, &unchanged, 1, false) == -EINVAL && unchanged==0xa5);
    Error *error=NULL;
    CHECK(memory_region_init_ram_nomigrate(&ram_a, NULL, "debug-a", 0x1000, &error));
    CHECK(memory_region_init_ram_nomigrate(&ram_b, NULL, "debug-b", 0x1000, &error));
    memory_region_init_io(&io, NULL, &ops, NULL, "debug-mmio", 0x1000);
    CHECK(memory_region_init_rom_nomigrate(&rom, NULL, "debug-rom", 0x1000, &error));
    CHECK(memory_region_init_rom_device_nomigrate(&romd, NULL, &ops, NULL, "debug-romd", 0x1000, &error));
    memory_region_init_ram_device_ptr(&device_ram, NULL, "debug-device-ram", sizeof(device_bytes), device_bytes);
    memory_region_init_alias(&alias, NULL, "debug-alias", &ram_a, 0, 0x1000);
    memory_region_add_subregion(get_system_memory(), DATA, &ram_a);
    memory_region_add_subregion(get_system_memory(), DATA+0x1000, &ram_b);
    memory_region_add_subregion(get_system_memory(), DATA+0x2000, &io);
    memory_region_add_subregion(get_system_memory(), DATA+0x4000, &rom);
    memory_region_add_subregion(get_system_memory(), DATA+0x5000, &device_ram);
    memory_region_add_subregion(get_system_memory(), DATA+0x6000, &romd);
    memory_region_add_subregion(get_system_memory(), 0x61000000, &alias);
    static const uint8_t code[] = {0x01,0x20,0xfe,0xe7};
    CHECK(address_space_write(&address_space_memory,CODE,MEMTXATTRS_UNSPECIFIED,code,sizeof(code))==MEMTX_OK);
    CPUARMState *env=&ARM_CPU(first_cpu)->env;
    env->regs[13]=0x2001fff0;env->regs[15]=CODE;env->thumb=1;
    vm_start();return qemu_default_main();
}
