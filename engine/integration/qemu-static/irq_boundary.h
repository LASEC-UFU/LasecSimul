/* Private instruction-boundary experiment, not a public CPU ABI.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_IRQ_BOUNDARY_H
#define LQ_IRQ_BOUNDARY_H
void lq_test_checkpoint_mmio_boundary(CPUState *,MemoryRegion *,uintptr_t,uint64_t,unsigned);
struct LqTcgArmCheckpointMemory;
int lq_test_checkpoint_active_code16(CPUState *,const struct LqTcgArmCheckpointMemory *,uint32_t,uint16_t *);
void lq_test_checkpoint_before_recompile(CPUState *);
#endif
