/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "target/arm/cpu-features.h"
#include "hw/arm/armv7m.h"
#include "hw/resettable.h"
#include "hw/core/sysemu-cpu-ops.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/replay.h"
#include "migration/vmstate.h"
#include "migration/qemu-file.h"
#include "io/channel-buffer.h"
#include "arm_snapshot_internal.h"
#include "ptimer_snapshot.h"
#include "clock_restore.h"

static int save_core_systick(GByteArray *blob, SysTickState *s, const LqTcgPtimerSnapshot *timer)
{
    /* Private-core clocks have no native mul/div subsections. Keep this
     * restriction explicit instead of inventing an ambiguous payload shape. */
    if (s->cpuclk->multiplier != 1 || s->cpuclk->divider != 1 ||
        s->refclk->multiplier != 1 || s->refclk->divider != 1) return -ENOTSUP;
    uint8_t section[16 + 12 + LQ_TCG_PTIMER_WIRE_SIZE + 1] = {0};
    stl_be_p(section,4);stl_be_p(section+4,LQ_TCG_ARM_SYSTICK_CORE_VERSION);
    stl_be_p(section+8,sizeof(section)-16);
    stl_be_p(section+16,s->control);stq_be_p(section+20,s->tick);
    int status = lq_tcg_ptimer_encode(timer,section+28,LQ_TCG_PTIMER_WIRE_SIZE);
    if (!status) g_byte_array_append(blob,section,sizeof(section));
    return status;
}

/* The non-security NVIC v4 payload has a fixed numeric shape: 512 vectors,
 * priority group, then the standalone sentinel. Write every vector, including
 * unused ones. The consumer still validates the same complete wire section.
 * Other models/versions keep the generic producer below. */
static int save_nvic_section(GByteArray *blob,const NVICState *s)
{
    uint8_t section[16 + NVIC_MAX_VECTORS * 6 + 4 + 1] = {0};
    if(blob->len > UINT32_MAX-sizeof(section))return -EOVERFLOW;
    stl_be_p(section,3);stl_be_p(section+4,4);
    stl_be_p(section+8,sizeof(section)-16);
    for(unsigned i=0;i<NVIC_MAX_VECTORS;++i){
        const VecInfo *v=&s->vectors[i];uint8_t *p=section+16+i*6;
        stw_be_p(p,(uint16_t)v->prio);
        p[2]=v->enabled;p[3]=v->pending;p[4]=v->active;p[5]=v->level;
    }
    stl_be_p(section+16+NVIC_MAX_VECTORS*6,s->prigroup[M_REG_NS]);
    g_byte_array_append(blob,section,sizeof(section));return 0;
}

#include "arm_snapshot_numeric.inc"

static int save_section(GByteArray *blob, unsigned tag,
                        const VMStateDescription *desc, void *opaque)
{
    if (!desc) {
        return -ENOTSUP;
    }
    if(tag==1 && desc==&vmstate_cpu_common && desc->version_id==1 &&
       !desc->pre_save && !desc->post_save && tcg_enabled())return save_common_numbers(blob,opaque);
    if(tag==2 && arm_numbers_supported(desc,opaque))return save_arm_numbers(blob,desc,opaque);
    if(tag==5 && desc->version_id==1 && !desc->pre_save && !desc->post_save &&
       !desc->subsections && ((ARMv7MDwtState*)opaque)->cpuclk)return save_dwt_numbers(blob,opaque);
    QIOChannelBuffer *channel = qio_channel_buffer_new(4096);
    QEMUFile *file = qemu_file_new_output(QIO_CHANNEL(channel));
    int status = vmstate_save_state(file, desc, opaque, NULL);
    if (!status) {
        /* A standalone VMState reader peeks for a subsection after fields. */
        qemu_put_byte(file, 0);
        status = qemu_fflush(file);
    }
    if (!status) {
        status = qemu_file_get_error(file);
    }
    if (!status && (blob->len > UINT32_MAX - 16u ||
                    channel->usage > UINT32_MAX - 16u - blob->len)) {
        status = -EOVERFLOW;
    }
    if (!status) {
        uint8_t header[16] = {0};
        stl_be_p(header, tag);
        stl_be_p(header + 4, desc->version_id);
        stl_be_p(header + 8, channel->usage);
        g_byte_array_append(blob, header, sizeof(header));
        /* Closing the channel frees its data, even with another reference. */
        g_byte_array_append(blob, channel->data, channel->usage);
    }
    int closed = qemu_fclose(file);
    object_unref(OBJECT(channel));
    return status ? (status < 0 ? status : -EIO) : closed;
}

int lq_tcg_arm_snapshot_context(LqTcgArmRunner *runner, ARMv7MState **out)
{
    LqTcgHostIo *io = runner ? runner->io : NULL;
    CPUState *cpu = io ? io->cpu : NULL;
    if (!out || !cpu || current_cpu != cpu || !qemu_cpu_is_self(cpu) ||
        !bql_locked() || qatomic_read(&cpu->running) || io->active ||
        icount_enabled() != ICOUNT_PRECISE || replay_mode != REPLAY_MODE_NONE ||
        cpu->icount_budget < 0 || cpu->icount_extra < 0 ||
        (uint64_t)cpu->icount_budget !=
        (uint64_t)cpu->neg.icount_decr.u16.low + cpu->icount_extra) {
        return -EINVAL;
    }
    if (!object_dynamic_cast(OBJECT(cpu), TYPE_ARM_CPU)) {
        return -ENOTSUP;
    }
    ARMCPU *arm = ARM_CPU(cpu);
    CPUARMState *env = &arm->env;
    if (!arm_feature(env, ARM_FEATURE_M) || !arm_feature(env, ARM_FEATURE_V7) ||
        !arm_feature(env, ARM_FEATURE_M_MAIN) || arm_feature(env, ARM_FEATURE_V8) ||
        !env->nvic || cpu_isar_feature(aa32_ras, arm) ||
        (arm->power_state != PSCI_ON && arm->power_state != PSCI_OFF)) {
        return -ENOTSUP;
    }
    Object *parent = OBJECT(env->nvic)->parent;
    if (!parent || !object_dynamic_cast(parent, TYPE_ARMV7M)) {
        return -ENOTSUP;
    }
    ARMv7MState *system = ARMV7M(parent);
    SysTickState *systick = &system->systick[M_REG_NS];
    ARMv7MDwtState *dwt = &system->dwt;
    const char *model = object_get_typename(OBJECT(cpu));
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    if (!DEVICE(parent)->realized || system->cpu != arm ||
        &system->nvic != env->nvic || !DEVICE(env->nvic)->realized ||
        !DEVICE(systick)->realized || !DEVICE(dwt)->realized ||
        env->nvic->num_irq < NVIC_INTERNAL_VECTORS ||
        env->nvic->num_irq > NVIC_MAX_VECTORS || strlen(model) >= 64 || now < 0 ||
        resettable_is_in_reset(OBJECT(cpu)) ||
        resettable_is_in_reset(OBJECT(env->nvic)) ||
        resettable_is_in_reset(OBJECT(systick)) || resettable_is_in_reset(OBJECT(dwt))) {
        return -ENOTSUP;
    }
    *out = system;
    return 0;
}

int lq_tcg_arm_snapshot_capture(LqTcgArmRunner *runner,uint8_t **data,size_t *size)
{
    if (!data || !size) {
        return -EINVAL;
    }
    ARMv7MState *system;
    int status = lq_tcg_arm_snapshot_context(runner, &system);
    if (status) {
        return status;
    }
    LqTcgHostIo *io = runner->io;
    CPUState *cpu = io->cpu;
    ARMCPU *arm = system->cpu;
    CPUARMState *env = &arm->env;
    SysTickState *systick = &system->systick[M_REG_NS];
    ARMv7MDwtState *dwt = &system->dwt;
    const char *model = object_get_typename(OBJECT(cpu));
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    uint8_t header[LQ_TCG_ARM_SNAPSHOT_HEADER] = {0};
    LqTcgClockSample clock;
    status = lq_tcg_clock_capture(cpu, &clock);
    if (!status) {
        status = lq_tcg_clock_encode(&clock, header + 160, LQ_TCG_CLOCK_WIRE_SIZE);
    }
    if (status) {
        return status;
    }
    LqTcgPtimerCore *route = lq_tcg_ptimer_core_find(systick->ptimer);
    LqTcgPtimerSnapshot timer;
    if (route) {
        status = lq_tcg_ptimer_core_capture(route,&timer);
        LqTcgClockDeadline frontier;
        if (!status) status = lq_tcg_clock_deadline(&clock,&clock,clock.reported_global_ns,&frontier);
        if (!status && (timer.core_now_ps != frontier.edge_ps || dwt->since_ns < 0 ||
                        dwt->since_ns > timer.native_now_ns)) status = -EXDEV;
        if (status) return status;
    }
    memcpy(header, "LQARMSS", 7);
    stl_be_p(header + 8, route ? LQ_TCG_ARM_SNAPSHOT_CORE_VERSION : LQ_TCG_ARM_SNAPSHOT_VERSION);
    stl_be_p(header + 16, sizeof(header));
    stl_be_p(header + 20, LQ_TCG_ARM_SNAPSHOT_SECTIONS);
    stq_be_p(header + 24, now);
    stq_be_p(header + 32, io->cycles);
    /* These defaults/fields are not all present in native subsections. */
    stl_be_p(header + 40, env->halt_reason);
    stl_be_p(header + 44, env->event_register);
    stl_be_p(header + 48, cpu->crash_occurred);
    stl_be_p(header + 52, env->nvic->num_irq);
    stl_be_p(header + 56, env->nvic->num_prio_bits);
    stl_be_p(header + 60, arm->pmsav7_dregion);
    stq_be_p(header + 64, clock_get(systick->cpuclk));
    stq_be_p(header + 72, clock_get(systick->refclk));
    stq_be_p(header + 80, clock_get(dwt->cpuclk));
    stq_be_p(header + 88, env->features);
    memcpy(header + 96, model, strlen(model));
    GByteArray *blob = g_byte_array_sized_new(8192);
    g_byte_array_append(blob, header, sizeof(header));
    const VMStateDescription *descs[] = {
        &vmstate_cpu_common, CPU_GET_CLASS(cpu)->sysemu_ops->legacy_vmsd,
        DEVICE_GET_CLASS(env->nvic)->vmsd, DEVICE_GET_CLASS(systick)->vmsd,
        DEVICE_GET_CLASS(dwt)->vmsd,
    };
    void *objects[] = {cpu, arm, env->nvic, systick, dwt};
    for (unsigned i = 0; i < G_N_ELEMENTS(descs) && !status; ++i) {
        status = i == 2 && descs[i] && descs[i]->version_id == 4 &&
                 !arm_feature(env,ARM_FEATURE_M_SECURITY) ? save_nvic_section(blob,env->nvic) :
                 i == 3 && route ? save_core_systick(blob,systick,&timer) :
                                  save_section(blob, i + 1, descs[i], objects[i]);
    }
    if (!status) {
        stl_be_p(blob->data + 12, blob->len);
        const size_t length = blob->len;
        uint8_t *captured = g_byte_array_free(blob, false);
        *data = captured;
        *size = length;
        return 0;
    }
    g_byte_array_unref(blob);
    return status;
}

int lq_tcg_arm_save(LqTcgArmRunner *runner, void *buf, size_t size, size_t *needed)
{
    if (!needed) return -EINVAL;
    uint8_t *data = NULL;
    size_t captured = 0;
    int status = lq_tcg_arm_snapshot_capture(runner,&data,&captured);
    if (status) return status;
    *needed = captured;
    if (buf && size < captured) status = -ENOSPC;
    else if (buf) memcpy(buf,data,captured);
    g_free(data);
    return status;
}

#include "direct_checkpoint_capture.inc"
