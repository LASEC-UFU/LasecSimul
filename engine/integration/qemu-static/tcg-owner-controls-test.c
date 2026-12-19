/* Real cross-thread exit and Cortex-M WFI/IRQ exception-return control.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "exec/cpu-common.h"
#include "qemu/main-loop.h"
#include "qemu/thread.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "prepared_run.h"
#include "arm_irq.h"

#define BASE 0x20001000u
static CPUState *target;
static QemuThread worker;
static QemuEvent entered, exit_sent, sleeping, sleep_checked, irq_sent;
static MemoryRegion doorbell;
static unsigned phase, calls, checks, reads, sleep_probes, irq_pulses;
static uint64_t resumed, wake_slots;
static bool running_seen, foreign_irq_rejected, done;
static int control;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "TCG owner check %d: %s\n", __LINE__, #x); abort(); } ++checks; } while (0)
int __real_tcg_cpu_exec(CPUState *cpu);
int __wrap_tcg_cpu_exec(CPUState *cpu);
bool __real_lq_tcg_request_exit(CPUState *cpu);
bool __wrap_lq_tcg_request_exit(CPUState *cpu);
bool __real_lq_tcg_arm_set_irq(CPUState *cpu, unsigned line, bool level);
bool __wrap_lq_tcg_arm_set_irq(CPUState *cpu, unsigned line, bool level);

/* Deliberately broken behavior exists only in this component fixture.
 * It proves that successful return values alone cannot satisfy the probe.
 */
bool __wrap_lq_tcg_request_exit(CPUState *cpu)
{
    if (control == 1 && cpu) {
        return true;
    }
    return __real_lq_tcg_request_exit(cpu);
}

bool __wrap_lq_tcg_arm_set_irq(CPUState *cpu, unsigned line, bool level)
{
    if (control == 2 && cpu && current_cpu == cpu &&
        qemu_cpu_is_self(cpu) && bql_locked() && !qatomic_read(&cpu->running) && line == 0) {
        return true;
    }
    return __real_lq_tcg_arm_set_irq(cpu, line, level);
}

static uint64_t read_doorbell(void *opaque, hwaddr address, unsigned size)
{
    CHECK(address == 0 && size == 4 && current_cpu == target);
    CHECK(qatomic_read(&target->running));
    ++reads;
    qemu_event_set(&entered);
    qemu_event_wait(&exit_sent);
    return 5;
}

static const MemoryRegionOps ops = {
    .read = read_doorbell, .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {.min_access_size = 4, .max_access_size = 4},
    .impl = {.min_access_size = 4, .max_access_size = 4},
};

static void observe_sleep(CPUState *cpu, run_on_cpu_data data)
{
    CPUARMState *env = &ARM_CPU(cpu)->env;
    CHECK(cpu == target && current_cpu == cpu && qemu_cpu_is_self(cpu) && bql_locked());
    CHECK(cpu->halted && env->regs[15] == BASE + 0x42 && env->regs[6] == 0 && env->regs[7] == 0);
    ++sleep_probes;
    puts("TCG sleep probe: owner observed no guest progress"); fflush(stdout);
    qemu_event_set(&sleep_checked);
}

static void pulse_irq(CPUState *cpu, run_on_cpu_data data)
{
    CPUARMState *env = &ARM_CPU(cpu)->env;
    CHECK(cpu->halted && env->regs[15] == BASE + 0x42 && env->regs[6] == 0 && env->regs[7] == 0);
    CHECK(!lq_tcg_arm_set_irq(cpu, UINT_MAX, true));
    CHECK(lq_tcg_arm_set_irq(cpu, 0, true));
    CHECK(lq_tcg_arm_set_irq(cpu, 0, false));
    CHECK(cpu->interrupt_request & CPU_INTERRUPT_HARD);
    ++irq_pulses;
    puts("TCG IRQ pulse: pending after line lowered"); fflush(stdout);
    qemu_event_set(&irq_sent);
}

static void *requester(void *opaque)
{
    qemu_event_wait(&entered);
    /* The guest is executing its MMIO instruction. Its owner cannot finish
     * that instruction until this foreign thread publishes the exit. */
    CHECK(!qemu_cpu_is_self(target) && qatomic_read(&target->running));
    running_seen = true;
    CHECK(!lq_tcg_arm_set_irq(target, 0, true));
    foreign_irq_rejected = true;
    CHECK(lq_tcg_request_exit(target));
    qemu_event_set(&exit_sent);
    qemu_event_wait(&sleeping);
    /* RR tests its idle predicate and sleeps under BQL. Publish queued work
     * under that same mutex, then release it before waiting for the owner. */
    bql_lock();
    async_run_on_cpu(target, observe_sleep, RUN_ON_CPU_NULL);
    bql_unlock();
    qemu_event_wait(&sleep_checked);
    bql_lock();
    async_run_on_cpu(target, pulse_irq, RUN_ON_CPU_NULL);
    bql_unlock();
    qemu_event_wait(&irq_sent);
    return NULL;
}

int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if (done) {
        return EXCP_INTERRUPT;
    }
    CHECK(cpu == target && ++calls < 1000);
    CPUARMState *env = &ARM_CPU(cpu)->env;
    LqTcgPreparedResult result;
    if (phase == 0) {
        CHECK(lq_tcg_run_prepared(cpu, 1000000, __real_tcg_cpu_exec, &result));
        if (result.slots) {
            CHECK(result.slots == 1 && result.exception == EXCP_INTERRUPT && reads == 1);
            CHECK(env->regs[15] == BASE + 2 && env->regs[0] == 5);
            printf("TCG foreign exit: slots=%" PRIu64 " reads=%u pc=%u r0=%u\n", result.slots, reads, env->regs[15], env->regs[0]);
            phase = 1;
        }
    } else if (phase == 1) {
        CHECK(lq_tcg_run_prepared(cpu, 8 - resumed, __real_tcg_cpu_exec, &result));
        resumed += result.slots;
        CHECK(resumed <= 8);
        if (resumed == 8) {
            CHECK(env->regs[15] == BASE + 4 && env->regs[0] == 6 && reads == 1);
            phase = 2;
            printf("TCG foreign resume: slots=%" PRIu64 " r0=%u\n", resumed, env->regs[0]);
        }
    } else if (phase == 2) {
        env->regs[15] = BASE + 0x40;
        env->regs[6] = env->regs[7] = 0;
        CHECK(lq_tcg_run_prepared(cpu, 16, __real_tcg_cpu_exec, &result));
        if (result.slots) {
            CHECK(result.slots == 1 && result.exception == EXCP_HLT && cpu->halted);
            CHECK(env->regs[15] == BASE + 0x42);
            phase = 3;
            puts("TCG WFI control: slots=1 halted=1"); fflush(stdout);
            qemu_event_set(&sleeping);
        }
    } else {
        CHECK(sleep_probes == 1 && irq_pulses == 1);
        CHECK(lq_tcg_run_prepared(cpu, 32 - wake_slots, __real_tcg_cpu_exec, &result));
        wake_slots += result.slots;
        CHECK(wake_slots <= 32);
        if (wake_slots == 32) {
            CHECK(!cpu->halted && env->regs[15] == BASE + 0x44);
            CHECK(env->regs[6] == 1 && env->regs[7] == 1 && env->v7m.exception == 0);
            done = true;
            printf("TCG IRQ wake: slots=%" PRIu64 " sleep_probes=%u pulses=%u thread_r6=%u handler_r7=%u exception=%u\n",
                   wake_slots, sleep_probes, irq_pulses, env->regs[6], env->regs[7], env->v7m.exception);
            qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
        }
    }
    fflush(stdout);
    return result.exception;
}

static void write32(hwaddr address, uint32_t value)
{
    uint8_t bytes[4];
    stl_le_p(bytes, value);
    CHECK(address_space_write(cpu_get_address_space(target, 0), address, MEMTXATTRS_UNSPECIFIED, bytes, sizeof(bytes)) == MEMTX_OK);
}

int qemu_default_main(void)
{
    int status = qemu_main_loop();
    qemu_thread_join(&worker);
    CHECK(done && running_seen && foreign_irq_rejected && sleep_probes == 1 && irq_pulses == 1);
    qemu_cleanup(status);
    qemu_event_destroy(&entered); qemu_event_destroy(&exit_sent);
    qemu_event_destroy(&sleeping); qemu_event_destroy(&sleep_checked); qemu_event_destroy(&irq_sent);
    printf("TCG owner controls: passed=1 checks=%u foreign_running=1 foreign_irq_rejected=1\n", checks);
    return status;
}
int (*qemu_main)(void) = qemu_default_main;

int main(int argc, char **argv)
{
    qemu_init(argc, argv);
    const char *mode = getenv("LQEMU_TCG_OWNER_CONTROL");
    control = mode && !strcmp(mode, "no-exit") ? 1 : mode && !strcmp(mode, "no-irq") ? 2 : 0;
    CHECK(first_cpu && !CPU_NEXT(first_cpu));
    CHECK(!lq_tcg_request_exit(NULL));
    CHECK(!lq_tcg_arm_set_irq(first_cpu, 0, true));
    target = first_cpu;
    static const uint8_t code[] = {0x08, 0x68, 0x01, 0x30, 0xfe, 0xe7};
    static const uint8_t wake[] = {0x30, 0xbf, 0x01, 0x36, 0xfe, 0xe7};
    static const uint8_t handler[] = {0x01, 0x37, 0x70, 0x47};
    CHECK(address_space_write(&address_space_memory, BASE, MEMTXATTRS_UNSPECIFIED, code, sizeof(code)) == MEMTX_OK);
    CHECK(address_space_write(&address_space_memory, BASE + 0x40, MEMTXATTRS_UNSPECIFIED, wake, sizeof(wake)) == MEMTX_OK);
    CHECK(address_space_write(&address_space_memory, BASE + 0x80, MEMTXATTRS_UNSPECIFIED, handler, sizeof(handler)) == MEMTX_OK);
    write32(0x20000040, (BASE + 0x80) | 1); /* external IRQ 0 vector */
    write32(0xe000ed08, 0x20000000); /* VTOR */
    write32(0xe000e100, 1); /* NVIC ISER: external IRQ 0 enabled */
    MemoryRegionSection section = memory_region_find(get_system_memory(), 0x60000000, 0x1000);
    CHECK(!section.mr);
    memory_region_init_io(&doorbell, NULL, &ops, NULL, "tcg-exit-doorbell", 0x1000);
    memory_region_add_subregion(get_system_memory(), 0x60000000, &doorbell);
    CPUARMState *env = &ARM_CPU(target)->env;
    env->regs[0] = 0xdeadbeef; env->regs[1] = 0x60000000;
    env->regs[13] = 0x2001fff0; env->regs[15] = BASE; env->thumb = 1;
    qemu_event_init(&entered, false); qemu_event_init(&exit_sent, false);
    qemu_event_init(&sleeping, false); qemu_event_init(&sleep_checked, false); qemu_event_init(&irq_sent, false);
    qemu_thread_create(&worker, "tcg-exit-probe", requester, NULL, QEMU_THREAD_JOINABLE);
    vm_start();
    return qemu_default_main();
}
