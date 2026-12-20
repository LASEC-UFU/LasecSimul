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
#include "sysemu/cpu-timers.h"
#include "sysemu/cpus.h"
#include "sysemu/tcg.h"
#include "target/arm/cpu.h"
#include "arm_core.h"
#include "arm_run.h"
#include "arm_address_space.h"

#define TYPE_LQ_TCG_ARM_CORE "lqemu-tcg-arm-core"
OBJECT_DECLARE_SIMPLE_TYPE(LqTcgArmCore, LQ_TCG_ARM_CORE)
enum { CORE_FRESH, CORE_REALIZED, CORE_FAILED, CORE_DEVICES_QUIESCED, CORE_AS_RETIRED };
struct LqTcgArmCore {
    Object parent;
    ARMv7MState system;
    MemoryRegion memory;
    Clock *clock;
    unsigned state;
    LqTcgArmRunner *retired_runner;
    LqTcgAsRetirement as_retirement;
};

static void core_init(Object *obj)
{
    LqTcgArmCore *core = LQ_TCG_ARM_CORE(obj);
    memory_region_init(&core->memory, obj, "memory", UINT64_C(1) << 32);
    object_initialize_child(obj, "system", &core->system, TYPE_ARMV7M);
    core->clock = clock_new(obj, "cpu-clock");
}
static void register_core(void)
{
    static const TypeInfo info = {
        .name = TYPE_LQ_TCG_ARM_CORE, .parent = TYPE_OBJECT,
        .instance_size = sizeof(LqTcgArmCore), .instance_init = core_init,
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
    if (strcmp(cfg->model, "cortex-m4f")) {
        error_setg(errp, "unsupported ARM core model: %s", cfg->model);return -ENOTSUP;
    }
    if (!cfg->clock_hz || cfg->clock_hz > UINT64_C(1000000000000) ||
        cfg->external_irqs > NVIC_MAX_VECTORS - NVIC_INTERNAL_VECTORS ||
        cfg->priority_bits < 3 || cfg->priority_bits > 8) {
        error_setg(errp, "invalid ARM core clock/IRQ/priority configuration");return -EINVAL;
    }
    if (!tcg_enabled() || icount_enabled() != ICOUNT_PRECISE || first_cpu) {
        error_setg(errp, "ARM core bootstrap requires precise TCG and no existing CPU");return -EBUSY;
    }
    DeviceState *dev = DEVICE(&core->system);
    qdev_prop_set_string(dev, "cpu-type", ARM_CPU_TYPE_NAME("cortex-m4"));
    qdev_prop_set_uint32(dev, "num-irq", cfg->external_irqs);
    qdev_prop_set_uint8(dev, "num-prio-bits", cfg->priority_bits);
    object_property_set_link(OBJECT(dev), "memory", OBJECT(&core->memory), &error_abort);
    clock_set_hz(core->clock, cfg->clock_hz);
    qdev_connect_clock_in(dev, "cpuclk", core->clock);
    /* Mark before native realization: failure can leave a created CPU or
     * device callbacks. Never unref that graph as if it were still fresh. */
    core->state = CORE_FAILED;
    if (!sysbus_realize(SYS_BUS_DEVICE(dev), errp)) return -EIO;
    icount_set_ps_per_inst(1000000000000.0 / cfg->clock_hz);
    core->state = CORE_REALIZED;
    return 0;
}
int lq_tcg_arm_core_discard_unrealized(LqTcgArmCore *core)
{
    if (!bql_locked() || !core) return -EINVAL;
    if (core->state != CORE_FRESH || core->system.cpu ||
        memory_region_is_mapped(&core->memory) || !QTAILQ_EMPTY(&core->memory.subregions)) return -EBUSY;
    object_unparent(OBJECT(core));object_unref(OBJECT(core));return 0;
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
    if (!io || io->cpu != cpu || io->active || qatomic_read(&cpu->running) ||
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
    /* No mutation before the complete preflight. Detach refuses an open gate
     * or an admitted request that still retains the CPU/runner flag. */
    if (!lq_tcg_exit_gate_detach(&runner->exit_gate)) return -EBUSY;
    clock_clear_callback(systick->cpuclk);
    clock_clear_callback(systick->refclk);
    clock_clear_callback(system->dwt.cpuclk);
    ptimer_free(systick->ptimer);
    systick->ptimer = NULL;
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
    io->cpu = NULL;
    core->retired_runner = runner;
    core->state = CORE_DEVICES_QUIESCED;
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
