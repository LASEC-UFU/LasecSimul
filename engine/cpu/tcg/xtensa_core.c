/* Board-independent Xtensa CPU graph. SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/main-loop.h"
#include "qemu/module.h"
#include "qemu/memalign.h"
#include "hw/clock.h"
#include "hw/qdev-clock.h"
#include "exec/memory.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/replay.h"
#include "sysemu/tcg.h"
#include "target/xtensa/cpu.h"
#include "target/xtensa/cpu_esp32s3.h"
#include "xtensa_core.h"
#ifdef LQEMU_XTENSA_RETIRE_EXPERIMENT
#include "xtensa_retire.h"
typedef struct LqTcgXtensaCpuReceipt {
    struct rcu_head rcu;
    unsigned complete;
} LqTcgXtensaCpuReceipt;
#endif

#define TYPE_LQ_TCG_XTENSA_CORE "lqemu-tcg-xtensa-core"
OBJECT_DECLARE_SIMPLE_TYPE(LqTcgXtensaCore,LQ_TCG_XTENSA_CORE)
struct LqTcgXtensaCore {
    Object parent;
    MemoryRegion memory;
    Clock *clock;
    XtensaCPU *cpu;
    unsigned state; /* fresh, native attempt, realized */
#ifdef LQEMU_XTENSA_RETIRE_EXPERIMENT
    LqTcgXtensaAsReceipt as_receipt;
    LqTcgXtensaCpuReceipt cpu_receipt;
    LqTcgXtensaRunner *retired_runner;
#endif
};
static struct {
    LqTcgXtensaCore *slots[2];
    const char *native_model;
    uint64_t clock_hz;
} runtime;

static void core_init(Object *obj)
{
    LqTcgXtensaCore *core=LQ_TCG_XTENSA_CORE(obj);
    memory_region_init(&core->memory,obj,"memory",UINT64_C(1)<<32);
    core->clock=clock_new(obj,"cpu-clock");
}
static void register_core(void)
{
    static const TypeInfo info={.name=TYPE_LQ_TCG_XTENSA_CORE,.parent=TYPE_OBJECT,
        .instance_size=sizeof(LqTcgXtensaCore),.instance_init=core_init};
    type_register_static(&info);
}
type_init(register_core)

LqTcgXtensaCore *lq_tcg_xtensa_core_new(Object *parent,const char *name,Error **errp)
{
    if(!bql_locked() || !parent || !name || !*name) {
        error_setg(errp,"Xtensa core construction requires BQL, parent and name");return NULL;
    }
    if(object_property_find(parent,name)) {
        error_setg(errp,"Xtensa core child already exists: %s",name);return NULL;
    }
    LqTcgXtensaCore *core=(LqTcgXtensaCore *)object_new_with_props(
        TYPE_LQ_TCG_XTENSA_CORE,parent,name,errp,NULL);
    if(core){object_ref(OBJECT(core));clock_setup_canonical_path(core->clock);}
    return core;
}
int lq_tcg_xtensa_core_realize(LqTcgXtensaCore *core,const LqTcgXtensaCoreConfig *cfg,Error **errp)
{
    if(!bql_locked() || !core || !cfg || !cfg->model)return -EINVAL;
    if(core->state)return -EBUSY;
#ifdef LQEMU_XTENSA_RETIRE_EXPERIMENT
    if(lq_tcg_xtensa_owner_stopping())return -EBUSY;
#endif
    const char *native=!strcmp(cfg->model,"esp32-lx6")?"esp32":
                       !strcmp(cfg->model,"esp32s3-lx7")?"esp32s3":NULL;
    if(!native){error_setg(errp,"unsupported Xtensa core model: %s",cfg->model);return -ENOTSUP;}
    if(!cfg->clock_hz || cfg->clock_hz>240000000 || cfg->core_id>1) {
        error_setg(errp,"invalid Xtensa core clock or core id");return -EINVAL;
    }
    if(current_cpu || !tcg_enabled() || icount_enabled()!=ICOUNT_PRECISE || replay_mode!=REPLAY_MODE_NONE ||
       runtime.slots[cfg->core_id] ||
       (runtime.native_model && (strcmp(runtime.native_model,native) || runtime.clock_hz!=cfg->clock_hz))) {
        error_setg(errp,"Xtensa core requires precise TCG, compatible clock/model and an unused core id");return -EBUSY;
    }
    /* Reject foreign/native-board CPUs before altering this graph. */
    CPUState *cpu;
    CPU_FOREACH(cpu) {
        if(qatomic_read(&cpu->running) || !cpu->stopped) {
            error_setg(errp,"Xtensa graph construction requires parked CPU owners");return -EBUSY;
        }
        if((!runtime.slots[0] || CPU(runtime.slots[0]->cpu)!=cpu) &&
           (!runtime.slots[1] || CPU(runtime.slots[1]->cpu)!=cpu)) {
            error_setg(errp,"Xtensa runtime contains a foreign CPU");return -EBUSY;
        }
    }
    ObjectClass *klass=cpu_class_by_name(TYPE_XTENSA_CPU,native);
    if(!klass){error_setg(errp,"Xtensa native model unavailable: %s",native);return -ENOTSUP;}
    core->state=1;runtime.slots[cfg->core_id]=core;
    runtime.native_model=native;runtime.clock_hz=cfg->clock_hz;
    core->cpu=XTENSA_CPU(object_new(object_class_get_name(klass)));
    object_property_add_child(OBJECT(core),"cpu",OBJECT(core->cpu));
    object_unref(OBJECT(core->cpu)); /* parent owns the CPU; core remains pinned */
    if(!strcmp(native,"esp32s3")) {
        core->cpu->env.ext=qemu_memalign(16,sizeof(CPUXtensaEsp32s3State));
        memset(core->cpu->env.ext,0,sizeof(CPUXtensaEsp32s3State));
    }
    core->cpu->env.sregs[PRID]=cfg->core_id?0xabab:0xcdcd;
    object_property_set_link(OBJECT(core->cpu),"memory",OBJECT(&core->memory),&error_abort);
    clock_set_hz(core->clock,cfg->clock_hz);
    qdev_connect_clock_in(DEVICE(core->cpu),"clk-in",core->clock);
    if(!qdev_realize(DEVICE(core->cpu),NULL,errp))return -EIO;
    /* Bare QOM children are not reset by a legacy board callback. Initialize
     * architectural state before exposing this CPU to its future owner. */
    cpu_reset(CPU(core->cpu));
    icount_set_ps_per_inst(1000000000000.0/cfg->clock_hz);
    core->state=2;return 0;
}
bool lq_tcg_xtensa_core_realization_started(const LqTcgXtensaCore *core)
{return core && core->state;}
int lq_tcg_xtensa_core_discard_unrealized(LqTcgXtensaCore *core)
{
    if(!core || !bql_locked())return -EINVAL;
    if(core->state || core->cpu || memory_region_is_mapped(&core->memory) ||
       !QTAILQ_EMPTY(&core->memory.subregions) ||
       qatomic_read(&OBJECT(core)->ref)!=2 || qatomic_read(&OBJECT(&core->memory)->ref)!=1 ||
       qatomic_read(&OBJECT(core->clock)->ref)!=1)return -EBUSY;
    object_unparent(OBJECT(core));object_unref(OBJECT(core));return 0;
}
MemoryRegion *lq_tcg_xtensa_core_memory(LqTcgXtensaCore *core)
{return core?&core->memory:NULL;}
CPUState *lq_tcg_xtensa_core_cpu(LqTcgXtensaCore *core)
{return core && core->state==2?CPU(core->cpu):NULL;}
Clock *lq_tcg_xtensa_core_clock(LqTcgXtensaCore *core)
{return core?core->clock:NULL;}
#ifdef LQEMU_XTENSA_RETIRE_EXPERIMENT
#include "xtensa_core_retire.inc"
#endif
