/* CPU selection used by the retained QMP/NMI path, without HMP commands.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "cpu.h"
#include "monitor/monitor.h"
#include "monitor-internal.h"
#include "monitor/hmp-target.h"
#include "sysemu/hw_accel.h"

int monitor_set_cpu(Monitor *monitor, int index)
{
    CPUState *cpu = qemu_get_cpu(index);
    if (!monitor || !cpu) return -1;
    char *path = object_get_canonical_path(OBJECT(cpu));
    g_free(monitor->mon_cpu_path);
    monitor->mon_cpu_path = path;
    return 0;
}
static CPUState *lq_monitor_cpu(Monitor *monitor)
{
    CPUState *cpu = NULL;
    if (monitor && monitor->mon_cpu_path)
        cpu = (CPUState *)object_resolve_path_type(monitor->mon_cpu_path, TYPE_CPU, NULL);
    if (!cpu) {
        cpu = first_cpu;
        if (cpu && monitor) monitor_set_cpu(monitor, cpu->cpu_index);
    }
    return cpu;
}
CPUState *mon_get_cpu(Monitor *monitor)
{
    CPUState *cpu = lq_monitor_cpu(monitor);
    if (cpu) cpu_synchronize_state(cpu);
    return cpu;
}
CPUArchState *mon_get_cpu_env(Monitor *monitor)
{
    CPUState *cpu = mon_get_cpu(monitor);
    return cpu ? cpu_env(cpu) : NULL;
}
int monitor_get_cpu_index(Monitor *monitor)
{
    CPUState *cpu = lq_monitor_cpu(monitor);
    return cpu ? cpu->cpu_index : UNASSIGNED_CPU_INDEX;
}
