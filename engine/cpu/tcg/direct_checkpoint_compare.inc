/* Semantic comparison only: no padding, pointers or unused wire buffers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static bool direct_clock_equal(const LqTcgClockSample *a,const LqTcgClockSample *b)
{
#define EQ(f) if(a->f!=b->f)return false
    EQ(mode);EQ(bias_ns);EQ(reported_global_ns);EQ(legacy_own_ns);EQ(legacy_global_ns);EQ(legacy_period_ps);
    EQ(own.now_ps);EQ(own.period_num);EQ(own.hz);EQ(own.phase);
    EQ(global.now_ps);EQ(global.period_num);EQ(global.hz);EQ(global.phase);
#undef EQ
    return true;
}
static bool direct_capture_equal(const LqTcgArmSnapshotState *a,const LqTcgArmSnapshotState *b)
{
#define EQ(f) if(a->f!=b->f){fprintf(stderr,"directFieldMismatch=%s\n",#f);return false;}
#define ARRAY(f) if(memcmp(a->f,b->f,sizeof(a->f))){fprintf(stderr,"directFieldMismatch=%s\n",#f);return false;}
    EQ(cpu.cycles);EQ(cpu.saved_ns);EQ(cpu.halted);EQ(cpu.interrupt_request);EQ(cpu.irq_line_state);
    EQ(cpu.exception_index);EQ(cpu.halt_reason);EQ(cpu.event_register);EQ(cpu.crash_occurred);EQ(cpu.powered_off);
    ARRAY(cpu.regs);EQ(cpu.xpsr);EQ(cpu.exclusive_addr);EQ(cpu.exclusive_val);EQ(cpu.exclusive_high);
    EQ(cpu.syndrome);EQ(cpu.fsr);EQ(cpu.fault_address);ARRAY(cpu.m);EQ(cpu.faultmask);EQ(cpu.primask);
    ARRAY(cpu.csselr);EQ(cpu.scr);EQ(cpu.other_sp);EQ(cpu.has_fpu);ARRAY(cpu.vfp_words);ARRAY(cpu.vfp_xregs);
    EQ(cpu.fpscr);ARRAY(cpu.m_fp);EQ(cpu.mpu_regions);EQ(cpu.mpu_rnr);ARRAY(cpu.mpu_base);ARRAY(cpu.mpu_size);ARRAY(cpu.mpu_access);
    EQ(controllers.saved_ns);EQ(controllers.shift_ns);EQ(controllers.num_irq);EQ(controllers.priority_group);
    for(unsigned i=0;i<512;++i){EQ(controllers.vectors[i].priority);EQ(controllers.vectors[i].enabled);
        EQ(controllers.vectors[i].pending);EQ(controllers.vectors[i].active);EQ(controllers.vectors[i].level);}
    EQ(controllers.ref_clock.period);EQ(controllers.ref_clock.multiplier);EQ(controllers.ref_clock.divider);
    EQ(controllers.cpu_clock.period);EQ(controllers.cpu_clock.multiplier);EQ(controllers.cpu_clock.divider);
    EQ(controllers.dwt_clock.period);EQ(controllers.dwt_clock.multiplier);EQ(controllers.dwt_clock.divider);
    EQ(controllers.systick_control);EQ(controllers.legacy_tick);EQ(controllers.timer_enabled);EQ(controllers.timer_limit);
    EQ(controllers.timer_delta);EQ(controllers.timer_period_frac);EQ(controllers.timer_period);EQ(controllers.timer_last);
    EQ(controllers.timer_next);EQ(controllers.timer_expiry);EQ(controllers.dwt_control);EQ(controllers.demcr);
    EQ(controllers.dwt_count);EQ(controllers.dwt_since);EQ(controllers.core_timer);
    if(a->controllers.core_timer || b->controllers.core_timer)return false;
    if(!direct_clock_equal(&a->saved_clock,&b->saved_clock) || !direct_clock_equal(&a->target_clock,&b->target_clock))return false;
    EQ(irq.pending_vector);EQ(irq.active_count);EQ(irq.pending_priority);EQ(irq.active_priority);EQ(irq.execution_priority);
    EQ(irq.line_asserted);EQ(irq.can_take);EQ(irq.ipsr_active);EQ(pending_service);EQ(control_requests);
    EQ(temporal.saved_frontier_ns);EQ(temporal.target_frontier_ns);EQ(temporal.interval_ns);EQ(temporal.active);
    EQ(temporal.exact_ns_origin);EQ(temporal.pending.edge_ps);EQ(temporal.pending.due);EQ(temporal.pending.exact_ns_origin);
#undef ARRAY
#undef EQ
    return true;
}
