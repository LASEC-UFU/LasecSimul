/* Appended to the full inventory-bound SysTick unit. Complete operations are
 * synchronous owner work, never an interleaved sequence of timer API calls.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static void lq_systick_work(CPUState *cpu, run_on_cpu_data data)
{
    LqSystickWork *work = data.host_ptr;
    switch (work->operation) {
    case LQ_SYS_READ:
        work->result = systick_read(work->timer, work->address, &work->data, work->size, work->attrs);break;
    case LQ_SYS_WRITE:
        work->result = systick_write(work->timer, work->address, work->value, work->size, work->attrs);break;
    case LQ_SYS_RESET: systick_reset(DEVICE(work->timer));break;
    case LQ_SYS_CPU_CLOCK: systick_cpuclk_update(work->timer, work->clock_event);break;
    case LQ_SYS_REF_CLOCK: systick_refclk_update(work->timer, work->clock_event);break;
    default: g_assert_not_reached();
    }
}
static bool lq_systick_forward(SysTickState *timer, unsigned operation, LqSystickWork *work)
{
    CPUState *owner = lq_tcg_module_owner_for_timer(timer->ptimer);
    if (!owner) return false;
    work->timer = timer;work->operation = operation;
    run_on_cpu(owner, lq_systick_work, RUN_ON_CPU_HOST_PTR(work));
    return true;
}
