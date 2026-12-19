/* Probe the real CPU address-space API with an observed RCU submission batch.
 * The bad baseline batch is intercepted, never submitted twice to live RCU.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/atomic.h"
#include "qemu/rcu.h"
#include "qemu-main.h"
#include "exec/cpu-common.h"
#include "exec/memory.h"
#include "sysemu/sysemu.h"
#include "sysemu/runstate.h"
#include "sysemu/cpus.h"

static unsigned checks;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "CPU AS check: %d %s\n", __LINE__, #x); abort(); } ++checks; } while (0)
typedef struct Submission { struct rcu_head *head; RCUCBFunc *callback; } Submission;
static Submission submissions[64];
static unsigned submitted;
static __thread bool capture;
static int retired, freed;
static RCUCBFunc *retire_callback, *free_callback;
static unsigned owner_barriers;
void __real_memory_listener_unregister(MemoryListener *);
void __wrap_memory_listener_unregister(MemoryListener *);
static void owner_barrier(CPUState *cpu, run_on_cpu_data data)
{
    unsigned *completed = data.host_ptr;
    CHECK(current_cpu == cpu && qemu_cpu_is_self(cpu) && !cpu->running);
    ++*completed;
}
void __wrap_memory_listener_unregister(MemoryListener *listener)
{
    __real_memory_listener_unregister(listener);
    if (capture) {
        /* physmem has not freed CPUAddressSpace yet. Its final commit must
         * execute on the real owner before this wrapper returns to destroy. */
        run_on_cpu(first_cpu, owner_barrier, RUN_ON_CPU_HOST_PTR(&owner_barriers));
    }
}
void __real_call_rcu1(struct rcu_head *, RCUCBFunc *);
void __wrap_call_rcu1(struct rcu_head *, RCUCBFunc *);
void __wrap_call_rcu1(struct rcu_head *head, RCUCBFunc *callback)
{
    if (!capture) { __real_call_rcu1(head, callback); return; }
    CHECK(submitted < ARRAY_SIZE(submissions));
    submissions[submitted++] = (Submission){head, callback};
}
static void observe_retire(struct rcu_head *head)
{
    retire_callback(head);
    qatomic_set(&retired, 1);
}
static void observe_free(struct rcu_head *head)
{
    if (!qatomic_read(&retired)) abort();
    free_callback(head);
    qatomic_set(&freed, 1);
}
int qemu_default_main(void) { int status = qemu_main_loop(); qemu_cleanup(status); return status; }
int (*qemu_main)(void) = qemu_default_main;
int main(int argc, char **argv)
{
    qemu_init(argc, argv);
    CPUState *cpu = first_cpu;
    CHECK(cpu && !cpu->running && cpu->num_ases == 1 && cpu->cpu_ases_count == 1);
    AddressSpace *space = cpu->as;
    CHECK(space && cpu->cpu_ases);
    /* Service initialization work on the real owner, without running guest
     * instructions. BQL is released by the synchronous queue wait. */
    run_on_cpu(cpu, owner_barrier, RUN_ON_CPU_HOST_PTR(&owner_barriers));
    rcu_read_lock();
    capture = true;
    cpu_address_space_destroy(cpu, 0);
    capture = false;
    CHECK(owner_barriers == 2);
    CHECK(cpu->as == NULL && cpu->cpu_ases == NULL && cpu->cpu_ases_count == 0);
    CHECK(submitted >= 2);
    unsigned duplicates = 0, retire_index = UINT_MAX;
    for (unsigned i = 0; i < submitted; ++i) {
        if (submissions[i].head == &space->rcu && retire_index == UINT_MAX) retire_index = i;
        for (unsigned j = 0; j < i; ++j) duplicates += submissions[i].head == submissions[j].head;
    }
    CHECK(retire_index != UINT_MAX);
    if (!duplicates) {
        CHECK(retire_index < submitted - 1);
        retire_callback = submissions[retire_index].callback;
        free_callback = submissions[submitted - 1].callback;
        submissions[retire_index].callback = observe_retire;
        submissions[submitted - 1].callback = observe_free;
        for (unsigned i = 0; i < submitted; ++i)
            __real_call_rcu1(submissions[i].head, submissions[i].callback);
    }
    rcu_read_unlock();
    if (!duplicates) {
        /* The standard drain drops BQL so the callback thread can complete. */
        drain_call_rcu();
        CHECK(qatomic_read(&retired) == 1 && qatomic_read(&freed) == 1);
    }
    printf("CPU address-space retirement: checks=%u submissions=%u duplicates=%u retired=%d freed=%d\n",
           checks, submitted, duplicates, qatomic_read(&retired), qatomic_read(&freed));
    fflush(stdout);
    printf("CPU address-space owner barriers: completed=%u initial=1 unregister=1\n", owner_barriers);
    fflush(stdout);
    qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
    return qemu_default_main();
}
