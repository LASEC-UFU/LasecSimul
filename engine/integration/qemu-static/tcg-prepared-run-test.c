/* Real Thumb execution through a bounded prepared TCG slice.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "exec/cpu-common.h"
#include "qemu/main-loop.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "sysemu/cpu-timers.h"
#include "prepared_run.h"

#define BASE 0x20001000u
static const uint64_t budgets[] = {0, 1, 2, 3, 7, 31, 255, 65535, 65536, 70001};
static unsigned stage, calls, checks;
static uint64_t delivered, total;
static uint64_t maximum_granted, maximum_slots;
static uint32_t expected_pc = BASE, expected_r0 = 0xdeadbeef;
static bool done, contexts, pending, clamp, mmio_run, slept, zero;
static unsigned execute_calls;
static MemoryRegion mmio;
static unsigned reads, writes;
static uint64_t accounted;
static uint32_t written;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "TCG slice check %d: %s\n", __LINE__, #x); abort(); } ++checks; } while (0)
int __real_tcg_cpu_exec(CPUState *cpu);
int __wrap_tcg_cpu_exec(CPUState *cpu);

static void account(void)
{
    CHECK(current_cpu && qemu_cpu_is_self(current_cpu));
    int64_t before = current_cpu->icount_budget;
    icount_update(current_cpu);
    CHECK(current_cpu->icount_budget <= before);
    accounted += before - current_cpu->icount_budget;
}

static uint64_t mmio_read(void *opaque, hwaddr address, unsigned size)
{
    CHECK(address == 0 && size == 4);
    account();
    ++reads;
    return 41;
}

static void mmio_write(void *opaque, hwaddr address, uint64_t value, unsigned size)
{
    CHECK(address == 0 && size == 4);
    account();
    ++writes;
    written = value;
}

static const MemoryRegionOps ops = {
    .read = mmio_read, .write = mmio_write, .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {.min_access_size = 4, .max_access_size = 4},
    .impl = {.min_access_size = 4, .max_access_size = 4},
};

static int execute(CPUState *cpu)
{
    ++execute_calls;
    return __real_tcg_cpu_exec(cpu);
}

static void oracle(CPUARMState *env, uint64_t slots)
{
    for (uint64_t i = 0; i < slots; ++i) {
        if (expected_pc == BASE) {
            expected_r0 = 0;
            expected_pc += 2;
        } else if (expected_pc == BASE + 2) {
            ++expected_r0;
            expected_pc += 2;
        } else {
            expected_pc = BASE + 2;
        }
    }
    CHECK(env->regs[15] == expected_pc && env->regs[0] == expected_r0);
}

int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if (done) {
        return EXCP_INTERRUPT;
    }
    CHECK(++calls < 10000);
    CPUARMState *env = &ARM_CPU(cpu)->env;
    CHECK(env->regs[15] == expected_pc && env->regs[0] == expected_r0);
    LqTcgPreparedResult result;
    if (!contexts) {
        int64_t budget = cpu->icount_budget, extra = cpu->icount_extra;
        uint16_t low = cpu->neg.icount_decr.u16.low;
        result = (LqTcgPreparedResult) {111, 222, -333};
        CHECK(!lq_tcg_run_prepared(NULL, 1, execute, &result));
        CHECK(!lq_tcg_run_prepared(cpu, 1, NULL, &result));
        CHECK(!lq_tcg_run_prepared(cpu, 1, execute, NULL));
        bql_lock();
        CHECK(!lq_tcg_run_prepared(cpu, 1, execute, &result));
        bql_unlock();
        ++cpu->icount_extra;
        CHECK(!lq_tcg_run_prepared(cpu, 1, execute, &result));
        --cpu->icount_extra;
        CHECK(result.granted == 111 && result.slots == 222 && result.exception == -333);
        CHECK(cpu->icount_budget == budget && cpu->icount_extra == extra &&
              cpu->neg.icount_decr.u16.low == low && execute_calls == 0);
        contexts = true;
    }
    if (!pending) {
        cpu_exit(cpu);
        CHECK(lq_tcg_run_prepared(cpu, 17, execute, &result));
        CHECK(result.slots == 0 && result.exception == EXCP_INTERRUPT);
        CHECK(env->regs[15] == expected_pc && env->regs[0] == expected_r0);
        pending = true;
        puts("TCG slice pending exit: no instruction executed");
        return result.exception;
    }
    if (stage == ARRAY_SIZE(budgets)) {
        if (!clamp) {
            CHECK(cpu->icount_budget >= 3);
            /* Simulate a nearer scheduler deadline by reducing, never
             * increasing, the original prepared timer allowance. */
            cpu->icount_budget = 3;
            cpu->neg.icount_decr.u16.low = 3;
            cpu->icount_extra = 0;
            CHECK(lq_tcg_run_prepared(cpu, UINT64_MAX, execute, &result));
            CHECK(result.granted == 3 && result.slots == 3);
            oracle(env, result.slots);
            clamp = true;
            printf("TCG slice clamp: granted=%" PRIu64 " slots=%" PRIu64 "\n", result.granted, result.slots);
        } else if (!mmio_run) {
            env->regs[15] = BASE + 0x20;
            CHECK(lq_tcg_run_prepared(cpu, 8, execute, &result));
            CHECK(result.granted == 8 && result.slots == 8);
            CHECK(reads == 1 && writes == 1 && written == 42 && accounted > 0);
            CHECK(env->regs[15] == BASE + 0x28 && env->regs[0] == 42);
            expected_pc = env->regs[15];
            expected_r0 = env->regs[0];
            mmio_run = true;
            printf("TCG slice MMIO: granted=%" PRIu64 " slots=%" PRIu64 " reads=%u writes=%u value=%u accounted=%" PRIu64 "\n",
                   result.granted, result.slots, reads, writes, written, accounted);
        } else {
            env->regs[15] = BASE + 8;
            CHECK(lq_tcg_run_prepared(cpu, 16, execute, &result));
            CHECK(result.granted == 16 && result.slots == 1 && result.exception == EXCP_HLT);
            CHECK(cpu->halted && env->regs[15] == BASE + 10 && env->regs[0] == expected_r0);
            slept = done = true;
            printf("TCG slice WFI: granted=%" PRIu64 " slots=%" PRIu64 " halted=%d\n", result.granted, result.slots, cpu->halted);
            qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
        }
        total += result.slots;
        return result.exception;
    }
    unsigned before_calls = execute_calls;
    CHECK(lq_tcg_run_prepared(cpu, budgets[stage] - delivered,
                              execute, &result));
    CHECK(result.slots <= result.granted && result.granted <= budgets[stage] - delivered);
    maximum_granted = MAX(maximum_granted, result.granted);
    maximum_slots = MAX(maximum_slots, result.slots);
    if (budgets[stage] == 0) {
        CHECK(execute_calls == before_calls && result.slots == 0);
        zero = true;
    }
    oracle(env, result.slots);
    delivered += result.slots;
    total += result.slots;
    if (delivered == budgets[stage]) {
        printf("TCG slice row: {\"budget\":%" PRIu64 ",\"delivered\":%" PRIu64
               ",\"pc\":%u,\"r0\":%u,\"calls\":%u}\n",
               budgets[stage], delivered, expected_pc, expected_r0, calls);
        fflush(stdout);
        delivered = 0;
        ++stage;
    }
    return result.exception;
}

int qemu_default_main(void)
{
    int status = qemu_main_loop();
    qemu_cleanup(status);
    CHECK(done && contexts && pending && clamp && mmio_run && slept && zero && stage == ARRAY_SIZE(budgets));
    CHECK(maximum_granted >= 65536 && maximum_slots >= 65536);
    printf("TCG prepared slices: stages=%u slots=%" PRIu64 " checks=%u\n", stage, total, checks);
    printf("TCG slice refill: maximum_granted=%" PRIu64 " maximum_slots=%" PRIu64 "\n", maximum_granted, maximum_slots);
    puts("TCG slice controls: contexts=1 pending=1 clamp=1 mmio=1 sleep=1 zero=1");
    return status;
}
int (*qemu_main)(void) = qemu_default_main;

int main(int argc, char **argv)
{
    qemu_init(argc, argv);
    CHECK(first_cpu && !CPU_NEXT(first_cpu));
    LqTcgPreparedResult invalid = {111, 222, -333};
    CHECK(!lq_tcg_run_prepared(first_cpu, 1, execute, &invalid));
    CHECK(invalid.granted == 111 && invalid.slots == 222 && invalid.exception == -333);
    static const uint8_t code[] = {0x00, 0x20, 0x01, 0x30, 0xfd, 0xe7, 0x00, 0xbf, 0x30, 0xbf};
    CHECK(address_space_write(&address_space_memory, BASE, MEMTXATTRS_UNSPECIFIED,
                              code, sizeof(code)) == MEMTX_OK);
    static const uint8_t io_code[] = {0x02, 0x49, 0x08, 0x68, 0x01, 0x30, 0x08, 0x60,
                                     0xfe, 0xe7, 0x00, 0xbf, 0x00, 0x00, 0x00, 0x60};
    CHECK(address_space_write(&address_space_memory, BASE + 0x20, MEMTXATTRS_UNSPECIFIED,
                              io_code, sizeof(io_code)) == MEMTX_OK);
    MemoryRegionSection section = memory_region_find(get_system_memory(), 0x60000000, 0x1000);
    CHECK(!section.mr);
    memory_region_init_io(&mmio, NULL, &ops, NULL, "tcg-slice-mmio", 0x1000);
    memory_region_add_subregion(get_system_memory(), 0x60000000, &mmio);
    CPUARMState *env = &ARM_CPU(first_cpu)->env;
    env->regs[0] = expected_r0;
    env->regs[13] = 0x2001fff0;
    env->regs[15] = BASE;
    env->thumb = 1;
    vm_start();
    return qemu_default_main();
}
