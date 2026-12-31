/* Appended inside the TLB owner; use the owner's valid-mode invariant.
 * SPDX-License-Identifier: GPL-3.0-or-later */
void lq_checkpoint_journal_rearm(CPUState *cpu)
{
    assert_cpu_is_self(cpu);
    qemu_spin_lock(&cpu->neg.tlb.c.lock);
    /* A fill sets c.dirty before publishing an entry. A flush updates the
     * bitmap and clears direct/victim tables under this same lock. Thus,
     * when we acquire the lock, modes with a clear bit have no translations. */
    for(uint16_t work=cpu->neg.tlb.c.dirty;work;work&=work-1){
        unsigned mmu=ctz32(work),n=tlb_n_entries(&cpu->neg.tlb.f[mmu]);
        for(unsigned i=0;i<n;++i)
            tlb_reset_dirty_range_locked(&cpu->neg.tlb.f[mmu].table[i],0,UINTPTR_MAX);
        for(unsigned i=0;i<CPU_VTLB_SIZE;++i)
            tlb_reset_dirty_range_locked(&cpu->neg.tlb.d[mmu].vtable[i],0,UINTPTR_MAX);
    }
    qemu_spin_unlock(&cpu->neg.tlb.c.lock);
}
