/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "sysemu/cpus.h"
#include "clock_capture.h"
#include "clock_restore.h"
#include "clock_idle.h"
#include "exclusive_idle.h"
static int native_idle(CPUState *cpu,bool exiting,uint64_t *counter,uint64_t maximum,LqCpuIdleResult *out,bool retained)
{
    if(!cpu || !counter || !out || !bql_locked() || current_cpu!=cpu || !qemu_cpu_is_self(cpu))return -EINVAL;
    if((!retained && (first_cpu!=cpu || CPU_NEXT(cpu))) || !lq_tcg_clock_warp_held())return -ENOTSUP;
    if(cpu->running || !cpu->halted || cpu->stop || cpu->stopped || !cpu_work_list_empty(cpu) || exiting)return -EAGAIN;
    LqTcgClockSample sample;int status=lq_tcg_clock_capture(cpu,&sample);if(status)return status;
    if(sample.mode!=LQ_TCG_CLOCK_RATIONAL)return -ENOTSUP;
    if(cpu_has_work(cpu)){*out=(LqCpuIdleResult){0,true};return 0;}
    int64_t delta=qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL);
    if(delta==0){qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);*out=(LqCpuIdleResult){0,cpu_has_work(cpu)};return 0;}
    if(!maximum){*out=(LqCpuIdleResult){0,false};return 0;}
    if(maximum>UINT64_MAX-*counter)return -ERANGE;
    LqClock before=sample.own,after=before;if(!lq_clock_advance(&after,maximum))return -ERANGE;
    LqTime edge=after.now_ps;bool native=false;
    if(delta>=0) {
        int64_t absolute,raw;
        if(__builtin_add_overflow(sample.reported_global_ns,delta,&absolute) ||
           __builtin_sub_overflow(absolute,sample.bias_ns,&raw) || raw<0 || raw>=LQ_TIME_NEVER/1000)return -ERANGE;
        if(raw*1000<=edge){edge=raw*1000;after=before;if(!lq_clock_advance(&after,lq_clock_cycles_to(&before,edge)))return -ERANGE;native=true;}
    }
    uint64_t cycles=lq_clock_cycles_to(&before,edge);if(cycles>maximum)return -ERANGE;
    status=retained?lq_tcg_clock_idle_retained(cpu,&before,&after,edge,true,native):
        native?lq_tcg_clock_idle_native(cpu,&before,&after,edge,true):lq_tcg_clock_idle(cpu,&before,&after,edge,true);
    if(status)return status;
    *counter+=cycles;
    if(!native && !retained){int published=lq_tcg_clock_publish_completed_single(cpu);if(published)g_error("exclusive idle publication failed (%d)",published);}
    qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);*out=(LqCpuIdleResult){cycles,cpu_has_work(cpu)};return 0;
}
int lq_tcg_exclusive_idle(CPUState *cpu,bool exiting,uint64_t *counter,uint64_t maximum,LqCpuIdleResult *out)
{return native_idle(cpu,exiting,counter,maximum,out,false);}
int lq_tcg_retained_idle(CPUState *cpu,bool exiting,uint64_t *counter,uint64_t maximum,LqCpuIdleResult *out)
{return native_idle(cpu,exiting,counter,maximum,out,true);}
