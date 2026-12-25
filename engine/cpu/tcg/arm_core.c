/* Bootstrap a CPU/core-device graph without a legacy MCU board.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/main-loop.h"
#include "qemu/module.h"
#include "hw/arm/armv7m.h"
#include "hw/clock.h"
#include "hw/qdev-clock.h"
#include "hw/qdev-properties.h"
#include "hw/sysbus.h"
#include "hw/ptimer.h"
#include "hw/resettable.h"
#include "hw/irq.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/cpus.h"
#include "sysemu/tcg.h"
#include "target/arm/cpu.h"
#include "arm_core.h"
#include "runtime_shutdown.h"
#include "arm_run.h"
#include "arm_map.h"
#include "clock_restore.h"
#include "arm_address_space.h"
#include "arm_retire_tcg.h"
#include "arm_service.h"
#include "lqemu/rcu-lifecycle.h"
#include "lqemu/cpu-lifecycle.h"
#include "lqemu/cpu-debug-exit.h"
#include "exec/gdbstub.h"
#include "exec/breakpoint.h"

#define TYPE_LQ_TCG_ARM_CORE "lqemu-tcg-arm-core"
OBJECT_DECLARE_SIMPLE_TYPE(LqTcgArmCore, LQ_TCG_ARM_CORE)
enum { CORE_FRESH, CORE_REALIZED, CORE_FAILED, CORE_DEVICES_QUIESCED,
       CORE_AS_RETIRED, CORE_CPU_RETIRED, CORE_CPU_RELEASED, CORE_FAILED_EMPTY };
static bool core_runtime_used;
static int core_child_ready(Object *, void *);
typedef struct LqTcgCpuRetirement {
    struct rcu_head rcu;
    unsigned complete;
} LqTcgCpuRetirement;
static void core_cpu_rcu_done(LqTcgCpuRetirement *);
struct LqTcgArmCore {
    Object parent;
    ARMv7MState system;
    MemoryRegion memory;
    Clock *clock;
    unsigned state;
    LqTcgArmRunner *retired_runner;
    LqTcgAsRetirement as_retirement;
    LqTcgCpuRetirement cpu_retirement;
    bool failed_cpu_retired, failed_cpu_unrealized;
    bool failed_devices_prepared, failed_dwt;
    MemoryRegion *failed_regions[6];
    unsigned failed_region_count;
};
static void core_cpu_timers_close(ARMCPU *cpu)
{
    for(unsigned i=0;i<NUM_GTIMERS;++i) {
        if(cpu->gt_timer[i])timer_free(cpu->gt_timer[i]);
        cpu->gt_timer[i]=NULL;
    }
}

static void core_init(Object *obj)
{
    lq_tcg_runtime_graph_acquire();
    LqTcgArmCore *core = LQ_TCG_ARM_CORE(obj);
    memory_region_init(&core->memory, obj, "memory", UINT64_C(1) << 32);
    object_initialize_child(obj, "system", &core->system, TYPE_ARMV7M);
    core->clock = clock_new(obj, "cpu-clock");
}
static void core_finalize(Object *obj){lq_tcg_runtime_graph_release();}
static void register_core(void)
{
    static const TypeInfo info = {
        .name = TYPE_LQ_TCG_ARM_CORE, .parent = TYPE_OBJECT,
        .instance_size = sizeof(LqTcgArmCore), .instance_init = core_init,
        .instance_finalize = core_finalize,
    };
    type_register_static(&info);
}
type_init(register_core)

LqTcgArmCore *lq_tcg_arm_core_new(Object *parent, const char *name, Error **errp)
{
    if (!bql_locked() || !parent || !name || !*name) {
        error_setg(errp, "ARM core construction requires BQL, parent and name");
        return NULL;
    }
    if(lq_tcg_runtime_closing()){error_setg(errp,"ARM runtime is closing");return NULL;}
    if (object_property_find(parent, name)) {
        error_setg(errp, "ARM core child already exists: %s", name);return NULL;
    }
    LqTcgArmCore *core=(LqTcgArmCore *)object_new_with_props(TYPE_LQ_TCG_ARM_CORE, parent, name, errp, NULL);
    /* object_new_with_props returns the reference owned by the parent. */
    if (core) {
        object_ref(OBJECT(core));
        /* instance_init ran before the core acquired its parent path. */
        clock_setup_canonical_path(core->clock);
    }
    return core;
}
int lq_tcg_arm_core_realize(LqTcgArmCore *core, const LqTcgArmCoreConfig *cfg, Error **errp)
{
    if (!bql_locked() || !core || !cfg || !cfg->model) return -EINVAL;
    if (core->state != CORE_FRESH) return -EBUSY;
    const char *native_model = !strcmp(cfg->model,"cortex-m4f") ? ARM_CPU_TYPE_NAME("cortex-m4") :
                               !strcmp(cfg->model,"cortex-m3") ? ARM_CPU_TYPE_NAME("cortex-m3") : NULL;
    if (!native_model) {
        error_setg(errp, "unsupported ARM core model: %s", cfg->model);return -ENOTSUP;
    }
    if (!cfg->clock_hz || cfg->clock_hz > UINT64_C(1000000000000) ||
        cfg->external_irqs > NVIC_MAX_VECTORS - NVIC_INTERNAL_VECTORS ||
        cfg->priority_bits < 3 || cfg->priority_bits > 8) {
        error_setg(errp, "invalid ARM core clock/IRQ/priority configuration");return -EINVAL;
    }
    if (!tcg_enabled() || icount_enabled() != ICOUNT_PRECISE ||
        ((first_cpu || core_runtime_used) && !lq_tcg_arm_service_admit(cfg)) || lq_tcg_runtime_closing()) {
        error_setg(errp, "ARM core bootstrap requires precise TCG, unused runtime and no existing CPU");return -EBUSY;
    }
    DeviceState *dev = DEVICE(&core->system);
    qdev_prop_set_string(dev, "cpu-type", native_model);
    qdev_prop_set_uint32(dev, "num-irq", cfg->external_irqs);
    qdev_prop_set_uint8(dev, "num-prio-bits", cfg->priority_bits);
    object_property_set_link(OBJECT(dev), "memory", OBJECT(&core->memory), &error_abort);
    clock_set_hz(core->clock, cfg->clock_hz);
    qdev_connect_clock_in(dev, "cpuclk", core->clock);
    /* Mark before native realization: failure can leave a created CPU or
     * device callbacks. Never unref that graph as if it were still fresh. */
    core->state = CORE_FAILED;
    core_runtime_used = true;
    if (!sysbus_realize(SYS_BUS_DEVICE(dev), errp)) return -EIO;
    icount_set_ps_per_inst(1000000000000.0 / cfg->clock_hz);
    core->state = CORE_REALIZED;
    return 0;
}
bool lq_tcg_arm_core_realization_started(const LqTcgArmCore *core)
{
    return core && core->state != CORE_FRESH;
}
int lq_tcg_arm_core_discard_unrealized(LqTcgArmCore *core)
{
    if (!bql_locked() || !core) return -EINVAL;
    if (core->state != CORE_FRESH || core->system.cpu ||
        memory_region_is_mapped(&core->memory) || !QTAILQ_EMPTY(&core->memory.subregions)) return -EBUSY;
    object_unparent(OBJECT(core));object_unref(OBJECT(core));return 0;
}
int lq_tcg_arm_core_rollback_empty(LqTcgArmCore **slot)
{
    if (!slot || !bql_locked()) return -EINVAL;
    LqTcgArmCore *core=*slot;if (!core)return 0;
    if (current_cpu || (first_cpu && !lq_tcg_arm_service_failed_build(core,NULL)) ||
        core->system.cpu || core->system.nvic.cpu) return -EBUSY;
    ARMv7MState *system=&core->system;
    if (core->state==CORE_FAILED) {
        if (system->enable_bitband || OBJECT(&system->dwt)->class ||
            system->systick[M_REG_NS].ptimer || system->board_memory!=&core->memory ||
            !QTAILQ_EMPTY(&core->memory.subregions)) return -ENOTSUP;
        DeviceState *nodes[]={DEVICE(&system->systick[M_REG_NS]),DEVICE(&system->nvic),DEVICE(system)};
        for(unsigned i=0;i<G_N_ELEMENTS(nodes);++i)
            if(qdev_is_realized(nodes[i]) || lqemu_vmstate_opaque_entries(nodes[i]))return -EBUSY;
        MemoryRegion *region;
        QTAILQ_FOREACH(region,&system->container.subregions,subregions_link)
            if(region!=&core->memory)return -ENOTSUP;
        for(unsigned i=0;i<G_N_ELEMENTS(system->bitband);++i) {
            if(qdev_is_realized(DEVICE(&system->bitband[i])) ||
                qatomic_load_acquire(&OBJECT(&system->bitband[i])->ref)!=1)return -EBUSY;
            int status=object_child_foreach(OBJECT(&system->bitband[i]),core_child_ready,NULL);
            if(status)return status;
        }
        /* The failed device may still own a default-bus reference. Keep the
         * embedded objects alive while detaching their bus/QOM roots. */
        clock_clear_callback(system->systick[M_REG_NS].cpuclk);
        clock_clear_callback(system->systick[M_REG_NS].refclk);
        if(core->memory.container) {
            if(core->memory.container!=&system->container)return -ENOTSUP;
            memory_region_del_subregion(&system->container,&core->memory);
        }
        for(unsigned i=0;i<G_N_ELEMENTS(nodes);++i)object_ref(OBJECT(nodes[i]));
        for(unsigned i=0;i<G_N_ELEMENTS(system->bitband);++i)object_unparent(OBJECT(&system->bitband[i]));
        for(unsigned i=0;i<G_N_ELEMENTS(nodes);++i)object_unparent(OBJECT(nodes[i]));
        core->state=CORE_FAILED_EMPTY;
    }
    if(core->state!=CORE_FAILED_EMPTY)return -EBUSY;
    return lq_tcg_arm_core_dispose(slot);
}
int lq_tcg_arm_core_rollback_unstarted(LqTcgArmCore **slot)
{
    if (!slot || !bql_locked()) return -EINVAL;
    LqTcgArmCore *core=*slot;if(!core)return 0;
    if(core->state==CORE_FAILED_EMPTY)return lq_tcg_arm_core_rollback_empty(slot);
    if(core->state!=CORE_FAILED || current_cpu)return -EBUSY;
    ARMCPU *arm=core->system.cpu;
    if(!arm)return lq_tcg_arm_core_rollback_empty(slot);
    CPUState *cpu=CPU(arm);
    if(first_cpu && !lq_tcg_arm_service_failed_build(core,cpu))return -EBUSY;
    /* In the fixed native ARMv7M realization sequence env.nvic is assigned
     * before qdev_realize(CPU). A non-NULL link therefore excludes this path,
     * including a CPU realization that returned failure after side effects. */
    if(arm->env.nvic || core->system.nvic.cpu || qdev_is_realized(DEVICE(cpu)) ||
       cpu->cpu_index!=UNASSIGNED_CPU_INDEX || cpu->as || cpu->cpu_ases ||
       cpu->cpu_ases_count || cpu->running || cpu->tb_jmp_cache ||
       !cpu_work_list_empty(cpu) || lqemu_vmstate_opaque_entries(cpu) ||
       arm->env.pmsav7.drbar || arm->env.pmsav7.drsr || arm->env.pmsav7.dracr)return -ENOTSUP;
    if(OBJECT(cpu)->parent!=OBJECT(&core->system) ||
       qatomic_load_acquire(&OBJECT(cpu)->ref)!=1)return -EBUSY;
    int status=object_child_foreach(OBJECT(cpu),core_child_ready,NULL);
    if(status)return status;
    /* Only the parent owns this never-published object. Native finalizers
     * release its GPIOs, debugger array, locks and thread/condition storage. */
    object_property_set_link(OBJECT(cpu),"memory",NULL,&error_abort);
    core->system.cpu=NULL;
    object_unparent(OBJECT(cpu));
    return lq_tcg_arm_core_rollback_empty(slot);
}
int lq_tcg_arm_core_rollback_registered(LqTcgArmCore **slot)
{
    if(!slot || !bql_locked())return -EINVAL;
    LqTcgArmCore *core=*slot;if(!core)return 0;
    if(core->state==CORE_FAILED_EMPTY)return lq_tcg_arm_core_rollback_empty(slot);
    if(core->state!=CORE_FAILED || current_cpu)return -EBUSY;
    ARMCPU *arm=core->system.cpu;
    if(!arm)return lq_tcg_arm_core_rollback_empty(slot);
    CPUState *cpu=CPU(arm);
    if(core->failed_cpu_retired) {
        if(!lq_tcg_arm_core_cpu_reclaimed(core))return -EAGAIN;
        arm->env.nvic=NULL;core->system.nvic.cpu=NULL;
        return lq_tcg_arm_core_rollback_unstarted(slot);
    }
    /* Only the pre-address-space/pre-vCPU failure boundary is supported.
     * Later failures retain ownership for the owner/AS teardown protocol. */
    if(!first_cpu || cpu->cpu_index==UNASSIGNED_CPU_INDEX)return lq_tcg_arm_core_rollback_unstarted(slot);
    if(((first_cpu!=cpu || CPU_NEXT(cpu)) && !lq_tcg_arm_service_failed_build(core,cpu)) || cpu->created || cpu->running ||
       qdev_is_realized(DEVICE(cpu)) || cpu->as || cpu->cpu_ases || cpu->cpu_ases_count ||
       !cpu_work_list_empty(cpu) || !cpu->tb_jmp_cache ||
       arm->env.nvic!=&core->system.nvic || core->system.nvic.cpu!=arm ||
       lqemu_vmstate_opaque_entries(cpu)!=2 || arm->env.pmsav7.drbar ||
       arm->env.pmsav7.drsr || arm->env.pmsav7.dracr ||
       arm->cpreg_indexes || arm->cpreg_values || arm->cpreg_vmstate_indexes || arm->cpreg_vmstate_values)
        return -ENOTSUP;
    if(OBJECT(cpu)->parent!=OBJECT(&core->system) ||
       qatomic_load_acquire(&OBJECT(cpu)->ref)!=1)return -EBUSY;
    int status=object_child_foreach(OBJECT(cpu),core_child_ready,NULL);
    if(status)return status;
    core_cpu_timers_close(arm);
    cpu_exec_unrealizefn(cpu);
    g_assert((!first_cpu || lq_tcg_arm_service_failed_build(core,NULL)) && !cpu->tb_jmp_cache && !lqemu_vmstate_opaque_entries(cpu));
    for(unsigned i=0;i<NB_MMU_MODES;++i) {
        cpu->neg.tlb.f[i].table=NULL;cpu->neg.tlb.f[i].mask=0;
        cpu->neg.tlb.d[i].fulltlb=NULL;
    }
    core->failed_cpu_retired=true;
    call_rcu(&core->cpu_retirement,core_cpu_rcu_done,rcu);
    return -EAGAIN;
}
int lq_tcg_arm_core_quiesce_devices(LqTcgArmCore *core, LqTcgArmRunner *runner)
{
    if (!core || !runner || !bql_locked()) return -EINVAL;
    if (core->state != CORE_REALIZED && core->state != CORE_DEVICES_QUIESCED &&
        core->state != CORE_AS_RETIRED) return -EINVAL;
    ARMv7MState *system = &core->system;
    CPUState *cpu = CPU(system->cpu);
    if (current_cpu != cpu || !qemu_cpu_is_self(cpu)) return -EPERM;
    if (core->state != CORE_REALIZED) {
        return core->retired_runner == runner ? 0 : -EINVAL;
    }
    LqTcgHostIo *io = runner->io;
    if (!io || io->cpu != cpu || io->active || lq_tcg_arm_map_bound(io) || lq_tcg_clock_warp_held() || qatomic_read(&cpu->running) ||
        !cpu_work_list_empty(cpu)) return -EBUSY;
    SysTickState *systick = &system->systick[M_REG_NS];
    MemoryRegion *regions[] = {
        &core->memory, &system->defaultmem, &system->nvic.sysregmem,
        &system->systickmem, &system->dwt.iomem, &system->dwt.demcr_mem,
    };
    DeviceState *devices[] = {
        DEVICE(systick), DEVICE(&system->dwt), DEVICE(&system->nvic), DEVICE(system),
    };
    if (system->enable_bitband || system->board_memory != &core->memory || !systick->ptimer)
        return -ENOTSUP;
    unsigned count = 0;
    MemoryRegion *region;
    QTAILQ_FOREACH(region, &system->container.subregions, subregions_link) ++count;
    if (count != G_N_ELEMENTS(regions)) return -ENOTSUP;
    for (unsigned i = 0; i < G_N_ELEMENTS(regions); ++i) {
        if (regions[i]->container != &system->container) return -ENOTSUP;
    }
    for (unsigned i = 0; i < G_N_ELEMENTS(devices); ++i) {
        if (!qdev_is_realized(devices[i]) || resettable_is_in_reset(OBJECT(devices[i])))
            return -EBUSY;
    }
    if (lqemu_cpu_debug_target_aliases(cpu, false) < 0) return -ENOTSUP;
    /* No mutation before the complete preflight. Detach refuses an open gate
     * or an admitted request that still retains the CPU/runner flag. */
    if (!lq_tcg_exit_gate_detach(&runner->exit_gate)) return -EBUSY;
    lqemu_cpu_debug_target_aliases(cpu, true);
    cpu->watchpoint_hit = NULL;
    CPUBreakpoint *bp;
    CPUWatchpoint *wp;
    while ((bp = QTAILQ_FIRST(&cpu->breakpoints))) cpu_breakpoint_remove_by_ref(cpu, bp);
    while ((wp = QTAILQ_FIRST(&cpu->watchpoints))) cpu_watchpoint_remove_by_ref(cpu, wp);
    clock_clear_callback(systick->cpuclk);
    clock_clear_callback(systick->refclk);
    clock_clear_callback(system->dwt.cpuclk);
    ptimer_free(systick->ptimer);
    systick->ptimer = NULL;
    /* Disconnecting an output does not lower its old CPU input. A pending
     * HARD would keep the stopped guest runnable after IO is invalidated. */
    qemu_set_irq(system->nvic.excpout, 0);
    sysbus_connect_irq(SYS_BUS_DEVICE(systick), 0, NULL);
    sysbus_connect_irq(SYS_BUS_DEVICE(&system->nvic), 0, NULL);
    memory_region_transaction_begin();
    for (unsigned i = 0; i < G_N_ELEMENTS(regions); ++i)
        memory_region_del_subregion(&system->container, regions[i]);
    memory_region_transaction_commit();
    for (unsigned i = 0; i < G_N_ELEMENTS(devices); ++i) {
        /* Removing QOM parents also removes default-system-bus/reset roots.
         * Retain an explicit reference until CPU/AS/RCU retirement completes;
         * the embedded devices cannot be finalized while old views survive. */
        object_ref(OBJECT(devices[i]));
        qdev_unrealize(devices[i]);
        object_unparent(OBJECT(devices[i]));
    }
    /* Listener commit work still borrows the CPU address-space slots. Their
     * retirement and an RCU grace period belong to the following phase. */
    process_queued_cpu_work(cpu);
    g_assert(cpu_work_list_empty(cpu));
    core_cpu_timers_close(system->cpu);
    cpu->stop=true;cpu_exit(cpu);
    io->cpu = NULL;
    core->retired_runner = runner;
    core->state = CORE_DEVICES_QUIESCED;
    return 0;
}
static bool core_failed_cpu_ready(LqTcgArmCore *core)
{
    CPUState *cpu=core->system.cpu?CPU(core->system.cpu):NULL;
    if(!cpu)return false;
    if(qdev_is_realized(DEVICE(cpu)))return true;
    /* The fixed M4 handler reached AS/vCPU creation but qdev has not marked
     * success. Earlier CPU failures have separate rollback paths. Never
     * infer complete resources from the created flag alone. */
    return cpu->created && ((first_cpu==cpu && !CPU_NEXT(cpu)) ||
        lq_tcg_arm_service_failed_build(core,cpu) || lq_tcg_arm_service_as_owner(cpu)) && cpu->cc &&
        cpu->as && cpu->cpu_ases && cpu->cpu_ases_count==1 && cpu->num_ases==1 &&
        cpu->memory==&core->system.container && cpu->tb_jmp_cache &&
        ARM_CPU(cpu)->env.nvic==&core->system.nvic && core->system.nvic.cpu==ARM_CPU(cpu) &&
        lqemu_vmstate_opaque_entries(cpu)==2 && lqemu_arm_mpu_storage(cpu,false)==96;
}
CPUState *lq_tcg_arm_core_failed_cpu(LqTcgArmCore *core)
{
    return bql_locked() && core && core->state==CORE_FAILED && core_failed_cpu_ready(core)?
        CPU(core->system.cpu):NULL;
}
int lq_tcg_arm_core_prepare_failed(LqTcgArmCore *core)
{
    if(!core || !bql_locked())return -EINVAL;
    if(current_cpu || core->state!=CORE_FAILED)return -EBUSY;
    if(core->failed_devices_prepared)return 0;
    ARMv7MState *system=&core->system;
    CPUState *cpu=system->cpu?CPU(system->cpu):NULL;
    if(!cpu || !core_failed_cpu_ready(core) || !cpu->created || cpu->running ||
       ((first_cpu!=cpu || CPU_NEXT(cpu)) && !lq_tcg_arm_service_failed_build(core,cpu)) || system->board_memory!=&core->memory ||
       core->memory.container!=&system->container || !QTAILQ_EMPTY(&core->memory.subregions) ||
       system->enable_bitband || qdev_is_realized(DEVICE(system)))return -ENOTSUP;
    bool dwt=OBJECT(&system->dwt)->class!=NULL;
    DeviceState *nodes[4];unsigned count=0;
    nodes[count++]=DEVICE(&system->systick[M_REG_NS]);
    if(dwt)nodes[count++]=DEVICE(&system->dwt);
    nodes[count++]=DEVICE(&system->nvic);nodes[count++]=DEVICE(system);
    for(unsigned i=0;i<count;++i)
        if(lqemu_vmstate_opaque_entries(nodes[i])!=(qdev_is_realized(nodes[i])?1:0))return -ENOTSUP;
    MemoryRegion *allowed[]={&core->memory,&system->defaultmem,&system->nvic.sysregmem,
        &system->systickmem,&system->dwt.iomem,&system->dwt.demcr_mem};
    MemoryRegion *regions[6],*region;unsigned region_count=0;
    QTAILQ_FOREACH(region,&system->container.subregions,subregions_link) {
        bool known=false;
        for(unsigned i=0;i<G_N_ELEMENTS(allowed);++i)if(region==allowed[i])known=true;
        if(!known || region_count==G_N_ELEMENTS(regions))return -ENOTSUP;
        regions[region_count++]=region;
    }
    bool bitband_live[2];
    for(unsigned i=0;i<G_N_ELEMENTS(system->bitband);++i) {
        Object *object=OBJECT(&system->bitband[i]);
        unsigned refs=qatomic_load_acquire(&object->ref);
        bitband_live[i]=refs!=0;
        if(!refs && !object->parent)continue; /* native successful tail already retired it */
        if(refs!=1 || object->parent!=OBJECT(system) || qdev_is_realized(DEVICE(object)))return -EBUSY;
        int status=object_child_foreach(object,core_child_ready,NULL);
        if(status)return status;
    }
    /* Keep initialized device storage and mapped IO alive. Unparent retires
     * their bus/reset/VMState roots before the machine-complete check, while
     * the owner later removes the exact supported overlays and callbacks. */
    for(unsigned i=0;i<count;++i)object_ref(OBJECT(nodes[i]));
    for(unsigned i=0;i<G_N_ELEMENTS(system->bitband);++i)
        if(bitband_live[i])object_unparent(OBJECT(&system->bitband[i]));
    for(unsigned i=0;i<count;++i)object_unparent(OBJECT(nodes[i]));
    memcpy(core->failed_regions,regions,region_count*sizeof(*regions));
    core->failed_region_count=region_count;core->failed_dwt=dwt;
    core->failed_cpu_unrealized=!qdev_is_realized(DEVICE(cpu));
    core->failed_devices_prepared=true;
    return 0;
}
int lq_tcg_arm_core_quiesce_failed(LqTcgArmCore *core,LqTcgArmRunner *runner)
{
    if(!core || !runner || !bql_locked())return -EINVAL;
    CPUState *cpu=core->system.cpu?CPU(core->system.cpu):NULL;
    if(!cpu || current_cpu!=cpu || !qemu_cpu_is_self(cpu))return -EPERM;
    if(core->failed_devices_prepared && (core->state==CORE_DEVICES_QUIESCED || core->state==CORE_AS_RETIRED))
        return core->retired_runner==runner?0:-EINVAL;
    if(core->state!=CORE_FAILED || !core->failed_devices_prepared)return -EBUSY;
    ARMv7MState *system=&core->system;
    LqTcgHostIo *io=runner->io;
    if(!io || io->cpu!=cpu || io->active || cpu->running || !cpu_work_list_empty(cpu) ||
       lq_tcg_arm_map_bound(io) || lq_tcg_clock_warp_held())return -EBUSY;
    if(lqemu_cpu_debug_target_aliases(cpu,false)<0)return -ENOTSUP;
    if(!lq_tcg_exit_gate_detach(&runner->exit_gate))return -EBUSY;
    lqemu_cpu_debug_target_aliases(cpu,true);cpu->watchpoint_hit=NULL;
    CPUBreakpoint *bp;CPUWatchpoint *wp;
    while((bp=QTAILQ_FIRST(&cpu->breakpoints)))cpu_breakpoint_remove_by_ref(cpu,bp);
    while((wp=QTAILQ_FIRST(&cpu->watchpoints)))cpu_watchpoint_remove_by_ref(cpu,wp);
    clock_clear_callback(system->systick[M_REG_NS].cpuclk);
    clock_clear_callback(system->systick[M_REG_NS].refclk);
    if(core->failed_dwt)clock_clear_callback(system->dwt.cpuclk);
    SysTickState *systick=&system->systick[M_REG_NS];
    if(systick->ptimer){ptimer_free(systick->ptimer);systick->ptimer=NULL;}
    qemu_set_irq(system->nvic.excpout,0);
    sysbus_connect_irq(SYS_BUS_DEVICE(systick),0,NULL);
    sysbus_connect_irq(SYS_BUS_DEVICE(&system->nvic),0,NULL);
    core_cpu_timers_close(ARM_CPU(cpu));
    cpu->stop=true;cpu_exit(cpu);
    memory_region_transaction_begin();
    for(unsigned i=0;i<core->failed_region_count;++i)
        memory_region_del_subregion(&system->container,core->failed_regions[i]);
    memory_region_transaction_commit();core->failed_region_count=0;
    process_queued_cpu_work(cpu);g_assert(cpu_work_list_empty(cpu));
    io->cpu=NULL;core->retired_runner=runner;
    core->state=CORE_DEVICES_QUIESCED;
    return 0;
}
int lq_tcg_arm_core_retire_address_spaces(LqTcgArmCore *core)
{
    if (!core || !bql_locked()) return -EINVAL;
    CPUState *cpu = core->system.cpu ? CPU(core->system.cpu) : NULL;
    if (!cpu) return -EINVAL;
    if (current_cpu != cpu || !qemu_cpu_is_self(cpu)) return -EPERM;
    if (core->state == CORE_AS_RETIRED) return 0;
    if (core->state != CORE_DEVICES_QUIESCED) return -EBUSY;
    int status = lq_tcg_as_retire(cpu, &core->system.container, &core->as_retirement);
    if (!status) core->state = CORE_AS_RETIRED;
    return status;
}
bool lq_tcg_arm_core_address_spaces_reclaimed(const LqTcgArmCore *core)
{
    return core && lq_tcg_as_reclaimed(&core->as_retirement);
}
static void core_cpu_rcu_done(LqTcgCpuRetirement *receipt)
{
    qatomic_store_release(&receipt->complete, 1);
}
bool lq_tcg_arm_core_cpu_reclaimed(const LqTcgArmCore *core)
{
    return core && qatomic_load_acquire(&core->cpu_retirement.complete);
}
int lq_tcg_arm_core_retire_cpu(LqTcgArmCore *core)
{
    if (!core || !bql_locked()) return -EINVAL;
    if (!lqemu_inproc_vcpu_exited() || current_cpu) return -EBUSY;
    if (core->state == CORE_CPU_RETIRED || core->state == CORE_CPU_RELEASED) return 0;
    if (core->state != CORE_AS_RETIRED || !lq_tcg_as_reclaimed(&core->as_retirement)) return -EBUSY;
    CPUState *cpu = CPU(core->system.cpu);
    if (cpu->running || !cpu->stopped || !cpu_work_list_empty(cpu) ||
        cpu->as || cpu->cpu_ases || cpu->cpu_ases_count) return -EBUSY;
    if (((first_cpu != cpu || CPU_NEXT(cpu)) && !lq_tcg_arm_service_terminal(cpu)) || qdev_is_realized(DEVICE(cpu))==core->failed_cpu_unrealized ||
        lqemu_armv7m_cpu_reset_handlers(cpu, false) || lqemu_vmstate_opaque_entries(cpu) != 2 ||
        !QTAILQ_EMPTY(&cpu->breakpoints) || !QTAILQ_EMPTY(&cpu->watchpoints) || cpu->watchpoint_hit)
        return -ENOTSUP;
    int status = lq_tcg_retired_tb_flush(cpu);
    if (status) return status;
    if(core->failed_cpu_unrealized)cpu_exec_unrealizefn(cpu);
    else qdev_unrealize(DEVICE(cpu));
    g_assert((!first_cpu || lq_tcg_arm_service_terminal(NULL)) && !qdev_is_realized(DEVICE(cpu)) && !cpu->tb_jmp_cache);
    g_assert(!lqemu_vmstate_opaque_entries(cpu) && cpu_work_list_empty(cpu));
    /* Native tlb_destroy frees storage but leaves these borrowed fields. */
    for (unsigned i = 0; i < NB_MMU_MODES; ++i) {
        cpu->neg.tlb.f[i].table = NULL;
        cpu->neg.tlb.f[i].mask = 0;
        cpu->neg.tlb.d[i].fulltlb = NULL;
    }
    if (cpu->gdb_regs) gdb_unregister_coprocessor_all(cpu);
    g_assert(!cpu->gdb_regs && !cpu->gdb_num_regs && !cpu->gdb_num_g_regs);
    core->state = CORE_CPU_RETIRED;
    call_rcu(&core->cpu_retirement, core_cpu_rcu_done, rcu);
    return 0;
}
int lq_tcg_arm_core_release_cpu(LqTcgArmCore *core)
{
    if (!core || !bql_locked()) return -EINVAL;
    if (core->state == CORE_CPU_RELEASED) return 0;
    if (core->state != CORE_CPU_RETIRED || !lq_tcg_arm_core_cpu_reclaimed(core)) return -EBUSY;
    CPUState *cpu = CPU(core->system.cpu);
    if (!lqemu_inproc_vcpu_exited() || current_cpu || cpu->running || !cpu->stopped ||
        qdev_is_realized(DEVICE(cpu)) || cpu->as || cpu->cpu_ases || cpu->cpu_ases_count ||
        cpu->tb_jmp_cache || !cpu_work_list_empty(cpu) || cpu->gdb_regs ||
        lqemu_vmstate_opaque_entries(cpu) || OBJECT(cpu)->parent != OBJECT(&core->system) ||
        OBJECT(cpu)->ref != 1) return -EBUSY;
    if (lqemu_arm_mpu_storage(cpu, false) == SIZE_MAX) return -ENOTSUP;
    lqemu_arm_mpu_storage(cpu, true);
    g_assert(lqemu_arm_mpu_storage(cpu, false) == 0);
    if(lq_tcg_arm_service_terminal(cpu)) {
        int status=lq_tcg_arm_service_split_threads(cpu);if(status)return status;
    }
    core->system.cpu = NULL;
    core->system.nvic.cpu = NULL;
    core->state = CORE_CPU_RELEASED;
    object_unparent(OBJECT(cpu));
    return 0;
}
static bool core_ref_ready(Object *object, unsigned expected)
{
    unsigned refs=qatomic_load_acquire(&object->ref);
    if (refs == expected) return true;
    const char *trace = getenv("LASECSIMUL_LQEMU_CORE_DISPOSE_TRACE");
    if (trace && !strcmp(trace, "1")) fprintf(stderr,
        "[LQEMU_CORE_GRAPH] type=%s ref=%u expected=%u\n",
        object_get_typename(object), refs, expected);
    return false;
}
static int core_child_ready(Object *object, void *opaque)
{
    if (object_dynamic_cast(object, TYPE_MEMORY_REGION)) {
        MemoryRegion *region = MEMORY_REGION(object);
        if (region->container || !QTAILQ_EMPTY(&region->subregions)) return -EBUSY;
        return core_ref_ready(object, 1) ? 0 : -EBUSY;
    }
    if (object_dynamic_cast(object, TYPE_CLOCK)) {
        if (CLOCK(object)->callback) return -EBUSY;
        return core_ref_ready(object, 2) ? 0 : -EBUSY; /* parent + input-clock list */
    }
    if (object_dynamic_cast(object, TYPE_IRQ))
        return core_ref_ready(object, 2) ? 0 : -EBUSY; /* parent + GPIO array */
    return -ENOTSUP;
}
int lq_tcg_arm_core_dispose(LqTcgArmCore **slot)
{
    if (!slot || !bql_locked()) return -EINVAL;
    LqTcgArmCore *core = *slot;
    if (!core) return 0;
    if ((uintptr_t)slot >= (uintptr_t)core && (uintptr_t)slot - (uintptr_t)core < sizeof(*core))
        return -EINVAL;
    bool empty_failure=core->state==CORE_FAILED_EMPTY;
    if (current_cpu || (first_cpu && !(empty_failure && lq_tcg_arm_service_failed_build(core,NULL)))) return -EBUSY;
    if (!empty_failure && (core->state != CORE_CPU_RELEASED || !lqemu_inproc_vcpu_exited() ||
        !lq_tcg_arm_core_cpu_reclaimed(core) || !lq_tcg_arm_core_address_spaces_reclaimed(core))) return -EBUSY;
    ARMv7MState *system = &core->system;
    if (system->cpu || system->nvic.cpu || system->systick[M_REG_NS].ptimer ||
        core->memory.container || !QTAILQ_EMPTY(&core->memory.subregions) ||
        system->board_memory != &core->memory || core->clock->callback) return -EBUSY;
    unsigned references = OBJECT(core)->parent ? 2 : 1; /* caller + optional parent */
    if (!core_ref_ready(OBJECT(core), references) || !core_ref_ready(OBJECT(core->clock), 1))
        return -EBUSY;
    DeviceState *devices[4];unsigned count=0;
    devices[count++]=DEVICE(&system->systick[M_REG_NS]);
    if(!empty_failure && (!core->failed_devices_prepared || core->failed_dwt))devices[count++]=DEVICE(&system->dwt);
    devices[count++]=DEVICE(&system->nvic);devices[count++]=DEVICE(system);
    for (unsigned i = 0; i < count; ++i) {
        if (qdev_is_realized(devices[i]) || devices[i]->parent_bus || OBJECT(devices[i])->parent ||
            !core_ref_ready(OBJECT(devices[i]), 1)) return -EBUSY;
        if (lqemu_vmstate_opaque_entries(devices[i])) return -EBUSY;
        int status = object_child_foreach(OBJECT(devices[i]), core_child_ready, NULL);
        if (status) return status;
    }
    /* The internal property may hold a strong MR reference. Temporarily
     * remove/restore it to distinguish that reference from an external pin.
     * The MR's own parent reference keeps it live throughout this preflight. */
    object_property_set_link(OBJECT(system), "memory", NULL, &error_abort);
    bool memory_ready = core_ref_ready(OBJECT(&core->memory), 1);
    object_property_set_link(OBJECT(system), "memory", OBJECT(&core->memory), &error_abort);
    if (!memory_ready) return -EBUSY;
    object_property_set_link(OBJECT(system), "memory", NULL, &error_abort);
    for (unsigned i = 0; i < count; ++i) {
        object_unref(OBJECT(devices[i]));
        g_assert(OBJECT(devices[i])->ref == 0);
    }
    object_unparent(OBJECT(core));
    *slot = NULL;
    object_unref(OBJECT(core));
    if(empty_failure && !first_cpu)core_runtime_used=false;
    return 0;
}
MemoryRegion *lq_tcg_arm_core_memory(LqTcgArmCore *core)
{
    return core ? &core->memory : NULL;
}
CPUState *lq_tcg_arm_core_cpu(LqTcgArmCore *core)
{
    return core && core->state == CORE_REALIZED ? CPU(core->system.cpu) : NULL;
}
Clock *lq_tcg_arm_core_clock(LqTcgArmCore *core)
{
    return core ? core->clock : NULL;
}
