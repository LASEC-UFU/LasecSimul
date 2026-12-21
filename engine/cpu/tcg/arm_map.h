/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_MAP_H
#define LQEMU_TCG_ARM_MAP_H
#include "host_io.h"
#include "target/arm/cpu.h"
#include "qemu/rcu.h"

typedef struct LqTcgArmMapping LqTcgArmMapping;
typedef struct LqTcgArmMapRetirement {
    struct rcu_head rcu;
    unsigned state, pending;
} LqTcgArmMapRetirement;
typedef struct LqTcgArmMap {
    LqTcgHostIo *io;
    MemoryRegion *root;
    LqTcgArmMapping *regions;
    struct LqTcgArmMap *next;
    bool registered;
} LqTcgArmMap;

/* Zero-initialized context, live non-v8 ARMv7-M Main CPU with one AS.
 * Owner under BQL between slices; the owner thread must not change.
 * Requires the native TLB entry point linked through the function below.
 * Buffers are borrowed; caller keeps them, CPU, io and host alive and
 * closes/drains external memory users before unmapping/destruction.
 * Native QOM/RCU references retain each mapping's metadata after detach.
 */
int lq_tcg_arm_map_init(LqTcgArmMap *map, LqTcgHostIo *io);
int lq_tcg_arm_map_add(LqTcgArmMap *map, uint32_t base, uint32_t size,
                      void *host, unsigned access);
int lq_tcg_arm_map_remove(LqTcgArmMap *map, uint32_t base);
int lq_tcg_arm_map_destroy(LqTcgArmMap *map);
/* Owner under BQL. Includes a registered map with zero regions. */
bool lq_tcg_arm_map_bound(const LqTcgHostIo *io);
/* As destroy, with a fresh zeroed receipt retained until completion. Tracks
 * only regions present at this call, not previously removed mappings. Receipt
 * follows their actual QOM finalization and native RAMBlock RCU callbacks,
 * including callbacks queued while destroying a retained FlatView. External
 * pins delay completion. Keep host buffers/IO/receipt alive and stop MMIO
 * producers before detaching. No wait under BQL; no ownership of buffers. */
int lq_tcg_arm_map_destroy_tracked(LqTcgArmMap *, LqTcgArmMapRetirement *);
bool lq_tcg_arm_map_reclaimed(const LqTcgArmMapRetirement *);

/* Component link: --wrap=arm_cpu_tlb_fill_align and
 * --defsym=__wrap_arm_cpu_tlb_fill_align=lq_tcg_arm_map_tlb_fill.
 * Preserves native MPU/translation failures, then applies map policy.
 */
bool lq_tcg_arm_map_tlb_fill(CPUState *cpu, CPUTLBEntryFull *out, vaddr address,
                            MMUAccessType access, int mmu_idx, MemOp memop,
                            int size, bool probe, uintptr_t ra);
G_NORETURN void lq_tcg_arm_map_permission_fault(CPUState *cpu, vaddr address,
                                               MMUAccessType access, int mmu_idx,
                                               uintptr_t ra);
#endif
