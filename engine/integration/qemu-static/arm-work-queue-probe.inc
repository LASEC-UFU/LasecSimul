/* Private deterministic admission/race probe, never part of product DLLs.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "target/arm/cpu.h"
#include <windows.h>
static unsigned work_probe_mode;
static bool work_probe_armed;
static uint64_t work_probe_counts[5]; /* queued, executed, queries, drains, producer */
static void work_probe_callback(CPUState *cpu,run_on_cpu_data unused)
{
    g_assert(bql_locked() && current_cpu==cpu && !cpu->running);
    ++work_probe_counts[1];ARM_CPU(cpu)->env.regs[0]=42;
}
static DWORD WINAPI work_probe_producer(void *opaque)
{
    async_run_on_cpu(opaque,work_probe_callback,RUN_ON_CPU_NULL);
    return 0;
}
static void work_probe_enqueue(CPUState *cpu,bool thread)
{
    ++work_probe_counts[0];
    if(thread) {
        HANDLE producer=CreateThread(NULL,0,work_probe_producer,cpu,0,NULL);
        g_assert(producer && WaitForSingleObject(producer,10000)==WAIT_OBJECT_0);
        DWORD status=1;g_assert(GetExitCodeThread(producer,&status) && !status);
        g_assert(CloseHandle(producer));++work_probe_counts[4];
    } else async_run_on_cpu(cpu,work_probe_callback,RUN_ON_CPU_NULL);
}
__declspec(dllexport) void lq_test_work_control(unsigned mode)
{
    g_assert(mode<=3);work_probe_mode=mode;work_probe_armed=true;
    memset(work_probe_counts,0,sizeof(work_probe_counts));
}
__declspec(dllexport) uint64_t lq_test_work_stat(unsigned index)
{g_assert(index<G_N_ELEMENTS(work_probe_counts));return work_probe_counts[index];}
static void work_probe_enter(CPUState *cpu)
{
    if(work_probe_armed && (work_probe_mode==1 || work_probe_mode==3)) {
        work_probe_armed=false;work_probe_enqueue(cpu,false);
    }
}
static bool work_probe_empty(CPUState *cpu)
{
    ++work_probe_counts[2];bool empty=cpu_work_list_empty(cpu);
    if(work_probe_armed && work_probe_mode==2) {
        g_assert(empty);work_probe_armed=false;work_probe_enqueue(cpu,true);
    }
    /* Negative oracle control: deliberately misreport a pending queue. */
    return work_probe_mode==3?true:empty;
}
static void work_probe_drain(CPUState *cpu)
{++work_probe_counts[3];process_queued_cpu_work(cpu);}
