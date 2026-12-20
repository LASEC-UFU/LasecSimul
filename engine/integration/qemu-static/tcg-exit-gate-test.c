/* Real CPU request-exit admission/drain, with a deliberately held producer.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "qemu/main-loop.h"
#include "qemu/thread.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "sysemu/cpu-timers.h"
#include "arm_run.h"

#define BASE 0x20001000u
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "Exit gate check %d: %s\n", __LINE__, #x); abort(); } ++checks; } while (0)
static unsigned checks;
static LqTcgHostIo io;
static LqTcgArmRunner runner, replacement;
static QemuSemaphore admitted, release_request;
static int raw_calls, foreign_refused;
static bool done, worker_result;
int __real_tcg_cpu_exec(CPUState *);
bool __real_lq_tcg_request_exit(CPUState *);
bool __wrap_lq_tcg_request_exit(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);

bool __wrap_lq_tcg_request_exit(CPUState *cpu)
{
    int call = qatomic_fetch_inc(&raw_calls);
    if (call == 0) {
        qemu_sem_post(&admitted);
        if (qemu_sem_timedwait(&release_request, 5000)) abort();
    }
    return __real_lq_tcg_request_exit(cpu);
}
static uint32_t read_host(void *o, uint32_t a, unsigned size, uint64_t cycle, LqMmioResult *r)
{
    abort();
}
static void write_host(void *o, uint32_t a, uint32_t value, unsigned size, uint64_t cycle, LqMmioResult *r)
{
    abort();
}
static void *producer(void *opaque)
{
    bql_lock();
    foreign_refused = !lq_tcg_exit_gate_close(&runner.exit_gate) &&
                      !lq_tcg_exit_gate_detach(&runner.exit_gate);
    bql_unlock();
    worker_result = lq_tcg_arm_runner_request_exit(&runner);
    return NULL;
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if (done) return EXCP_INTERRUPT;
    bql_lock();
    LqCpuHost host = {NULL, read_host, write_host};
    CHECK(lq_tcg_host_io_init(&io, cpu, &host));
    CHECK(lq_tcg_arm_runner_init(&runner, &io) == 0);
    ARM_CPU(cpu)->env.regs[15] = BASE;
    bql_unlock();
    LqTcgArmRunResult ran;
    CHECK(lq_tcg_arm_run_resolved(&runner, 2, __real_tcg_cpu_exec, &ran) == 0);
    CHECK(ran.result.instructions == 2 && ran.result.cycles == 2);
    CHECK(ARM_CPU(cpu)->env.regs[0] == 42 && ARM_CPU(cpu)->env.regs[15] == BASE + 4);

    QemuThread worker;
    qemu_sem_init(&admitted, 0);qemu_sem_init(&release_request, 0);
    qemu_thread_create(&worker, "gate-producer", producer, NULL, QEMU_THREAD_JOINABLE);
    CHECK(qemu_sem_timedwait(&admitted, 5000) == 0);
    bql_lock();
    CHECK(foreign_refused);
    CHECK(qatomic_read(&raw_calls) == 1 && qatomic_read(&runner.exit_requested) == 1);
    CHECK(!lq_tcg_exit_gate_close(&runner.exit_gate));
    CHECK(!lq_tcg_exit_gate_detach(&runner.exit_gate));
    CHECK(runner.exit_gate.cpu == cpu && runner.exit_gate.requested == &runner.exit_requested);
    qatomic_set(&runner.exit_requested, 0);
    int native_exit = qatomic_read(&cpu->exit_request);
    CHECK(!lq_tcg_arm_runner_request_exit(&runner));
    CHECK(!qatomic_read(&runner.exit_requested) && qatomic_read(&raw_calls) == 1);
    CHECK(qatomic_read(&cpu->exit_request) == native_exit);
    qemu_sem_post(&release_request);
    bql_unlock();qemu_thread_join(&worker);bql_lock();
    CHECK(worker_result && qatomic_read(&cpu->exit_request));
    CHECK(lq_tcg_exit_gate_close(&runner.exit_gate));
    CHECK(lq_tcg_exit_gate_detach(&runner.exit_gate));
    CHECK(!runner.exit_gate.cpu && !runner.exit_gate.requested);
    CHECK(lq_tcg_exit_gate_close(&runner.exit_gate) && lq_tcg_exit_gate_detach(&runner.exit_gate));
    for (unsigned i = 0; i < 10000; ++i) CHECK(!lq_tcg_arm_runner_request_exit(&runner));
    CHECK(qatomic_read(&raw_calls) == 1 && !qatomic_read(&runner.exit_requested));
    CHECK(lq_tcg_arm_runner_init(&replacement, &io) == 0);
    CHECK(!lq_tcg_arm_runner_request_exit(&runner));
    CHECK(lq_tcg_arm_runner_request_exit(&replacement));
    CHECK(qatomic_read(&replacement.exit_requested) == 1 && qatomic_read(&raw_calls) == 2);
    CHECK(lq_tcg_exit_gate_close(&replacement.exit_gate));
    CHECK(lq_tcg_exit_gate_detach(&replacement.exit_gate));
    CHECK(!lq_tcg_arm_runner_request_exit(NULL) && !lq_tcg_exit_gate_request(NULL));
    qemu_sem_destroy(&admitted);qemu_sem_destroy(&release_request);
    done = true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
    bql_unlock();return EXCP_INTERRUPT;
}
int qemu_default_main(void)
{
    int status = qemu_main_loop();CHECK(done);qemu_cleanup(status);
    printf("Exit gate: checks=%u guest=2 raw=2 late=10000 foreign=refused drained=1 replacement=isolated\n", checks);
    return status;
}
int (*qemu_main)(void) = qemu_default_main;
int main(int argc, char **argv)
{
    qemu_init(argc, argv);CHECK(first_cpu && !CPU_NEXT(first_cpu));
    const uint8_t code[] = {41, 0x20, 1, 0x30, 0xfe, 0xe7};
    CHECK(address_space_write(&address_space_memory, BASE, MEMTXATTRS_UNSPECIFIED,
                             code, sizeof(code)) == MEMTX_OK);
    ARM_CPU(first_cpu)->env.thumb = 1;vm_start();return qemu_default_main();
}
