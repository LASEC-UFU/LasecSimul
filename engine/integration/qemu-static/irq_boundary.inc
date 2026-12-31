/* Included after checkpoint_before_mmio, inside the native CPU owner.
 * Preserve the full transaction origin; certify only an aligned STR (imm5)
 * Thumb16 at an owned adapter's first MMIO dispatch, without writeback or IT.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "irq_boundary.h"
#ifndef LQ_IRQ_BOUNDARY
#define LQ_IRQ_BOUNDARY 0
#endif
#ifndef LQ_IRQ_CORRUPT_ORIGIN
#define LQ_IRQ_CORRUPT_ORIGIN 0
#endif
void lq_test_checkpoint_before_recompile(CPUState *cpu)
{
#if LQ_IRQ_BOUNDARY
    ArmCheckpoint *s=arm_checkpoint;
    if(s && s->instance->cpu==cpu && lq_live_memory_bound(cpu) && !s->io_syndrome_valid){
        s->io_syndrome=ARM_CPU(cpu)->env.exception.syndrome;s->io_syndrome_valid=true;
    }
#endif
}
void lq_test_checkpoint_mmio_boundary(CPUState *cpu,MemoryRegion *mr,uintptr_t ra,uint64_t address,unsigned size)
{
#if LQ_IRQ_BOUNDARY
    ArmCheckpoint *s=arm_checkpoint;
    if(!s || s->instance->cpu!=cpu || !s->prefix || !ra || !lq_live_memory_bound(cpu))return;
    if(!mr || mr->ops!=&lq_tcg_host_region_ops || !mr->opaque)return;
    const LqTcgHostRegion *region=mr->opaque;
    if(region->io!=&s->instance->io || !(region->access&LQ_ACCESS_WRITE) ||
       address<region->base || address+size>(uint64_t)region->base+region->size)return;
    const bool instruction=cpu->exception_index<0;
    const uint32_t syndrome=s->io_syndrome_valid?s->io_syndrome:ARM_CPU(cpu)->env.exception.syndrome;
    /* Exactly the restoration performed by cpu_loop_exit_restore, once only.
     * Calling that function after this would restore icount a second time. */
    cpu_restore_state(cpu,ra);
    /* The quiescent context was validated before opening the checkpoint.
     * Re-entering snapshot_context here would correctly refuse a running CPU. */
    ARMv7MState *system=s->boundary_system;CPUARMState *e=&ARM_CPU(cpu)->env;uint16_t op=0;
    if(instruction && system && system->cpu==ARM_CPU(cpu) && e->nvic==&system->nvic &&
       e->thumb && !e->condexec_bits &&
       size==4 && address<=UINT32_MAX && !(address&3) &&
       !lq_test_checkpoint_active_code16(cpu,s->memory,e->regs[15],&op) && (op&0xf800)==0x6000 &&
       (uint32_t)(e->regs[(op>>3)&7]+4*((op>>6)&31))==(uint32_t)address){
        memcpy(&s->boundary.cpu,e,sizeof(*e));memcpy(&s->boundary.nvic,&system->nvic,sizeof(system->nvic));
        s->prefix=&s->boundary;s->boundary_verified=true;s->boundary_syndrome=syndrome;
#if LQ_IRQ_CORRUPT_ORIGIN
        if(s->plan.origin.cpu.regs[13]!=e->regs[13])s->plan.origin.cpu.regs[7]^=1;
#endif
        static __thread bool reported;
        if(!reported){fprintf(stderr,"irqBoundary=owned-aligned-str16,captured-after-restore\n");reported=true;}
    }
    s->deferred_instruction=instruction;s->deferred=true;s->instance->io.mmio_exit=true;
    cpu->exception_index=EXCP_INTERRUPT;cpu_loop_exit(cpu);
#endif
}
