/* Experimental library-only RCU shutdown protocol. Called after vCPU exit
 * and the I/O loop returned. Does not authorize module unload.
 * SPDX-License-Identifier: GPL-3.0-or-later */
typedef struct LqRcuProbe { struct rcu_head head; unsigned depth; } LqRcuProbe;
static unsigned lq_rcu_probe_completed;
static void lq_rcu_probe_callback(struct rcu_head *head)
{
    LqRcuProbe *probe = (LqRcuProbe *)head;
    qatomic_inc(&lq_rcu_probe_completed);
    if (probe->depth) {
        LqRcuProbe *next = g_new0(LqRcuProbe, 1);
        next->depth = probe->depth - 1;
        call_rcu1(&next->head, lq_rcu_probe_callback);
    }
    g_free(probe);
}
void lqemu_rcu_attach_main(void)
{
    if (!lq_rcu_registered) rcu_register_thread();
}
void lqemu_rcu_detach_current(void)
{
    if (lq_rcu_registered) {
        assert(get_ptr_rcu_reader()->ctr == 0);
        rcu_unregister_thread();
    }
}
int lqemu_rcu_stop_callbacks_prepared(void (*prepare)(void))
{
#if defined(LQEMU_LIBRARY) && defined(_WIN32)
    const char *enabled = getenv("LASECSIMUL_LQEMU_RCU_STOP");
    if (!enabled || strcmp(enabled, "1")) return 0;
    if (!lq_rcu_registered || get_ptr_rcu_reader()->ctr) return -1;
    /* No foreign RCU readers may remain, even quiescent ones. Their lifetime
     * is outside this shutdown's ownership. The callback reader is joined. */
    bool safe = true;
    struct rcu_reader_data *reader;
    qemu_mutex_lock(&rcu_registry_lock);
    QLIST_FOREACH(reader, &registry, node) {
        if (reader != get_ptr_rcu_reader() && reader != qatomic_read(&lq_rcu_callback_reader)) safe = false;
    }
    qemu_mutex_unlock(&rcu_registry_lock);
    if (!safe || qatomic_read(&lq_rcu_joined)) return -1;
    /* A quiescent caller may invalidate structures whose retired storage
     * must be reclaimed by the callback drain below. No callback thread is
     * stopped before that preparation has completed. */
    if (prepare) prepare();
    const char *probe = getenv("LASECSIMUL_LQEMU_RCU_SELFTEST");
    bool test = probe && !strcmp(probe, "1");
    if (test) {
        assert(!qatomic_read(&lq_rcu_probe_completed));
        for (unsigned i = 0; i < 4; ++i) {
            LqRcuProbe *first = g_new0(LqRcuProbe, 1);
            first->depth = 31;
            call_rcu1(&first->head, lq_rcu_probe_callback);
        }
    }
    bool locked = bql_locked();
    if (locked) bql_unlock();
    qatomic_set(&lq_rcu_stopping, true);
    qemu_event_set(&rcu_call_ready_event);
    qemu_thread_join(&lq_rcu_thread);
    qatomic_set(&lq_rcu_joined, true);
    if (locked) bql_lock();
    if (test) {
        assert(qatomic_read(&lq_rcu_probe_completed) == 128);
        fprintf(stderr, "[LQEMU] RCU recursive drain selftest callbacks=128\n");
    }
    fprintf(stderr, "[LQEMU] RCU callbacks drained and thread joined; pending=%d\n", qatomic_read(&rcu_call_count));
    return 1;
#else
    (void)prepare;
    return 0;
#endif
}
int lqemu_rcu_stop_callbacks(void)
{
    return lqemu_rcu_stop_callbacks_prepared(NULL);
}
