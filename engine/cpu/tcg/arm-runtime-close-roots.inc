/* Included in the private runtime close operation after instance disposal.
 * No fixture callbacks. SPDX-License-Identifier: GPL-3.0-or-later */
if(r->status){
    /* Preserve the existing failed-bootstrap close path. Its global roots
     * are intentionally outside successful-bootstrap root retirement. */
    qemu_sem_post(&r->shutdown_request);qemu_sem_wait(&r->shutdown_ready);
    if(r->shutdown_status)return r->shutdown_status;
    qemu_thread_join(&r->io);active_runtime=NULL;
}else{
    bql_lock();int roots_status=lq_tcg_runtime_roots_prepare(&r->roots);bql_unlock();
    if(roots_status)return roots_status;
    if(!r->roots.shutdown_complete){
        g_assert(!r->roots.io_joined);
        ++r->roots.shutdown_posts;
        qemu_sem_post(&r->shutdown_request);qemu_sem_wait(&r->shutdown_ready);
        if(r->shutdown_status)return r->shutdown_status;
        r->roots.shutdown_complete=true;
    }
    if(!r->roots.io_joined){
        qemu_thread_join(&r->io);active_runtime=NULL;r->roots.io_joined=true;
    }
    bql_lock();roots_status=lq_tcg_runtime_roots_finish(&r->roots);bql_unlock();
    if(roots_status)return roots_status;
}
