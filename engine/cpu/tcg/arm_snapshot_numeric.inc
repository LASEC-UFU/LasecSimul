/* Fixed numeric producers for the reviewed M4 wire grammar. The complete
 * existing decoders still validate every captured section. Generic VMState
 * remains the fallback for other models, schemas and optional subsections.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "sysemu/tcg.h"
#include "target/arm/gtimer.h"
#include "qemu/timer.h"
typedef struct SnapshotNumbers {
    uint8_t bytes[8192];
    size_t used;
    int error;
} SnapshotNumbers;

static void snapshot_number(SnapshotNumbers *w,uint64_t value,unsigned size)
{
    if(w->error)return;
    if(size>sizeof(w->bytes)-w->used){w->error=-EOVERFLOW;return;}
    uint8_t *p=w->bytes+w->used;
    switch(size){case 1:*p=value;break;case 4:stl_be_p(p,value);break;
    case 8:stq_be_p(p,value);break;default:g_assert_not_reached();}
    w->used+=size;
}
static void snapshot_subsection(SnapshotNumbers *w,const char *name,unsigned version)
{
    size_t length=strlen(name);
    snapshot_number(w,5,1);snapshot_number(w,length,1);
    if(w->error)return;
    if(length>255 || length>sizeof(w->bytes)-w->used){w->error=-EOVERFLOW;return;}
    memcpy(w->bytes+w->used,name,length);w->used+=length;
    snapshot_number(w,version,4);
}
static int snapshot_numbers_finish(GByteArray *blob,SnapshotNumbers *w,unsigned tag,unsigned version)
{
    snapshot_number(w,0,1);
    if(w->error)return w->error;
    if(blob->len>UINT32_MAX-16u || w->used>UINT32_MAX-16u-blob->len)return -EOVERFLOW;
    uint8_t header[16]={0};stl_be_p(header,tag);stl_be_p(header+4,version);stl_be_p(header+8,w->used);
    g_byte_array_append(blob,header,sizeof(header));g_byte_array_append(blob,w->bytes,w->used);return 0;
}
static int save_common_numbers(GByteArray *blob,const CPUState *cpu)
{
    SnapshotNumbers w;w.used=0;w.error=0;
    snapshot_number(&w,cpu->halted,4);snapshot_number(&w,cpu->interrupt_request,4);
    if(cpu->exception_index!=-1){
        snapshot_subsection(&w,"cpu_common/exception_index",1);snapshot_number(&w,(uint32_t)cpu->exception_index,4);
    }
    if(cpu->crash_occurred){snapshot_subsection(&w,"cpu_common/crash_occurred",1);snapshot_number(&w,1,1);}
    return snapshot_numbers_finish(blob,&w,1,1);
}
static bool arm_numbers_supported(const VMStateDescription *desc,ARMCPU *cpu)
{
    CPUARMState *e=&cpu->env;
    if(desc->version_id!=22 || strcmp(object_get_typename(OBJECT(cpu)),"cortex-m4-arm-cpu") ||
       !arm_feature(e,ARM_FEATURE_M) || !arm_feature(e,ARM_FEATURE_V7) || !arm_feature(e,ARM_FEATURE_PMSA) ||
       arm_feature(e,ARM_FEATURE_V8) || arm_feature(e,ARM_FEATURE_AARCH64) ||
       arm_feature(e,ARM_FEATURE_IWMMXT) || arm_feature(e,ARM_FEATURE_THUMB2EE) || arm_feature(e,ARM_FEATURE_M_SECURITY) ||
       cpu->cpreg_array_len || !cpu->pmsav7_dregion || cpu->pmsav7_dregion>16 ||
       !e->pmsav7.drbar || !e->pmsav7.drsr || !e->pmsav7.dracr ||
       e->pmsav7.rnr[M_REG_NS]>=cpu->pmsav7_dregion || e->serror.pending || cpu->wfxt_timer ||
       !cpu->gt_timer[GTIMER_PHYS] || !cpu->gt_timer[GTIMER_VIRT] ||
       (cpu->power_state!=PSCI_ON && cpu->power_state!=PSCI_OFF))return false;
    if(!arm_v7m_csselr_razwi(cpu) && (e->v7m.csselr[0]>R_V7M_CSSELR_INDEX_MASK ||
                                   e->v7m.csselr[1]>R_V7M_CSSELR_INDEX_MASK))return false;
    if(cpu_isar_feature(aa32_vfp_simd,cpu) &&
       ((vfp_get_fpcr(e)&~FPSCR_FPCR_MASK) || (vfp_get_fpsr(e)&~FPSCR_FPSR_MASK)))return false;
    return true;
}
static int save_arm_numbers(GByteArray *blob,const VMStateDescription *desc,ARMCPU *cpu)
{
    int status=desc->pre_save?desc->pre_save(cpu):0;
    if(status)return status<0?status:-EIO;
    CPUARMState *e=&cpu->env;SnapshotNumbers w;w.used=0;w.error=0;
#define N32(v) snapshot_number(&w,(uint32_t)(v),4)
#define N64(v) snapshot_number(&w,(uint64_t)(v),8)
#define ARRAY32(a,n) do{for(unsigned j=0;j<(n);++j)N32((a)[j]);}while(0)
#define ARRAY64(a,n) do{for(unsigned j=0;j<(n);++j)N64((a)[j]);}while(0)
    ARRAY32(e->regs,16);ARRAY64(e->xregs,32);N64(e->pc);N32(xpsr_read(e)&~XPSR_EXCP);
    N32(e->spsr);ARRAY64(e->banked_spsr,8);ARRAY32(e->banked_r13,8);ARRAY32(e->banked_r14,8);
    ARRAY32(e->usr_regs,5);ARRAY32(e->fiq_regs,5);ARRAY64(e->elr_el,4);ARRAY64(e->sp_el,4);
    /* The checked model has no cpreg arrays; retain the native pre-save hook
     * that establishes this field and brackets the PMU operation. */
    if(cpu->cpreg_vmstate_array_len)w.error=-ENOTSUP;
    N32(cpu->cpreg_vmstate_array_len);N64(e->exclusive_addr);N64(e->exclusive_val);N64(e->exclusive_high);
    N64(0);N32(e->exception.syndrome);N32(e->exception.fsr);N64(e->exception.vaddress);
    N64(timer_expire_time_ns(cpu->gt_timer[GTIMER_PHYS]));
    N64(timer_expire_time_ns(cpu->gt_timer[GTIMER_VIRT]));
    snapshot_number(&w,cpu->power_state==PSCI_OFF,1);
    if(cpu_isar_feature(aa32_vfp_simd,cpu)){
        snapshot_subsection(&w,"cpu/vfp",3);
        for(unsigned i=0;i<32;++i){N64(e->vfp.zregs[i].d[0]);N64(e->vfp.zregs[i].d[1]);}
        N32(e->vfp.xregs[0]);for(unsigned i=2;i<16;++i)N32(e->vfp.xregs[i]);N32(vfp_get_fpscr(e));
    }
    snapshot_subsection(&w,"cpu/m",4);
    N32(e->v7m.vecbase[M_REG_NS]);N32(e->v7m.basepri[M_REG_NS]);N32(e->v7m.control[M_REG_NS]);
    N32(e->v7m.ccr[M_REG_NS]);N32(e->v7m.cfsr[M_REG_NS]);N32(e->v7m.hfsr);N32(e->v7m.dfsr);
    N32(e->v7m.mmfar[M_REG_NS]);N32(e->v7m.bfar);N32(e->v7m.mpu_ctrl[M_REG_NS]);N32(e->v7m.exception);
    snapshot_subsection(&w,"cpu/m/faultmask-primask",1);N32(e->v7m.faultmask[M_REG_NS]);N32(e->v7m.primask[M_REG_NS]);
    if(!arm_v7m_csselr_razwi(cpu)){snapshot_subsection(&w,"cpu/m/csselr",1);ARRAY32(e->v7m.csselr,2);}
    snapshot_subsection(&w,"cpu/m/scr",1);N32(e->v7m.scr[M_REG_NS]);
    snapshot_subsection(&w,"cpu/m/other-sp",1);N32(e->v7m.other_sp);
    if(cpu_isar_feature(aa32_vfp_simd,cpu)){
        snapshot_subsection(&w,"cpu/m/fp",1);ARRAY32(e->v7m.fpcar,2);ARRAY32(e->v7m.fpccr,2);
        ARRAY32(e->v7m.fpdscr,2);ARRAY32(e->v7m.cpacr,2);N32(e->v7m.nsacr);
    }
    snapshot_subsection(&w,"cpu/pmsav7-rnr",1);N32(e->pmsav7.rnr[M_REG_NS]);
    snapshot_subsection(&w,"cpu/pmsav7",1);ARRAY32(e->pmsav7.drbar,cpu->pmsav7_dregion);
    ARRAY32(e->pmsav7.drsr,cpu->pmsav7_dregion);ARRAY32(e->pmsav7.dracr,cpu->pmsav7_dregion);
    snapshot_subsection(&w,"cpu/irq-line-state",1);N32(e->irq_line_state);
    if(e->event_register){snapshot_subsection(&w,"cpu/event",1);snapshot_number(&w,1,1);}
#undef ARRAY64
#undef ARRAY32
#undef N64
#undef N32
    status=w.error;
    if(desc->post_save){int post=desc->post_save(cpu);if(!status)status=post;}
    return status?(status<0?status:-EIO):snapshot_numbers_finish(blob,&w,2,22);
}
static int save_dwt_numbers(GByteArray *blob,const ARMv7MDwtState *dwt)
{
    SnapshotNumbers w;w.used=0;w.error=0;const Clock *clock=dwt->cpuclk;
    snapshot_number(&w,clock->period,8);
    if(clock->multiplier!=1 || clock->divider!=1){
        snapshot_subsection(&w,"clock/muldiv",1);
        snapshot_number(&w,clock->multiplier,4);snapshot_number(&w,clock->divider,4);
    }
    snapshot_number(&w,dwt->ctrl,4);snapshot_number(&w,dwt->demcr,4);snapshot_number(&w,dwt->count,4);
    snapshot_number(&w,(uint64_t)dwt->since_ns,8);return snapshot_numbers_finish(blob,&w,5,1);
}
