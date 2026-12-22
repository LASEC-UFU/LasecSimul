/* Global AddressSpace and view-cache retirement for the private ARM runtime.
 * Composed into the inventory-bound owned memory implementation.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/main-loop.h"
#include "sysemu/cpus.h"
#include "exec/address-spaces.h"
#include "lqemu/rcu-lifecycle.h"
#include "lqemu/stop-protocol.h"
#include "runtime_shutdown.h"
#include "runtime_spaces.h"
#include "runtime_quiescence.h"
typedef struct LqGlobalSpaceRetirement LqGlobalSpaceRetirement;
typedef struct LqGlobalSpaceBarrier {
    struct rcu_head rcu;
    LqGlobalSpaceRetirement *state;
} LqGlobalSpaceBarrier;
struct LqGlobalSpaceRetirement {
    LqGlobalSpaceBarrier spaces_barrier,views_barrier,cache_barrier;
    unsigned owner, phase;
    bool spaces_done, cache_done;
    LqTcgGlobalSpaces progress;
};
static LqGlobalSpaceRetirement lq_global_spaces;
static void lq_global_spaces_views_done(LqGlobalSpaceBarrier *barrier)
{ qatomic_store_release(&barrier->state->spaces_done,true); }
static void lq_global_spaces_retired(LqGlobalSpaceBarrier *barrier)
{
    LqGlobalSpaceRetirement *state=barrier->state;
    /* Address-space callbacks can enqueue FlatView destruction. A second
     * grace period follows that recursively queued work, on a distinct head. */
    call_rcu(&state->views_barrier,lq_global_spaces_views_done,rcu);
}
static void lq_global_cache_retired(LqGlobalSpaceBarrier *barrier)
{ qatomic_store_release(&barrier->state->cache_done,true); }
static bool lq_global_space_idle(AddressSpace *space,MemoryRegion *root)
{
    return space->root==root && root && !root->owner && !root->container &&
        QTAILQ_EMPTY(&root->subregions) && !root->alias && !root->ram_block &&
        QTAILQ_EMPTY(&space->listeners) && QLIST_EMPTY(&space->map_client_list) &&
        !qatomic_read(&space->bounce_buffer_size) && !space->ioeventfd_nb &&
        !space->ioeventfd_notifiers && !space->ioeventfds;
}
static bool lq_global_spaces_ready(void)
{
    unsigned count=0;AddressSpace *space;
    QTAILQ_FOREACH(space,&address_spaces,address_spaces_link){
        if(space!=&address_space_memory && space!=&address_space_io)return false;
        ++count;
    }
    if(count!=2 || !lq_global_space_idle(&address_space_memory,get_system_memory()) ||
       !lq_global_space_idle(&address_space_io,get_system_io()) ||
       !lqemu_view_cache || g_hash_table_size(lqemu_view_cache)!=2 || !lqemu_empty_view)return false;
    FlatView *memory=address_space_to_flatview(&address_space_memory),*io=address_space_to_flatview(&address_space_io);
    /* One reference per AS and cache entry; the empty view also has its
     * explicit permanent reference. No guessed external-pin allowance. */
    return lq_global_views_only(memory,io) && memory==lqemu_empty_view && memory!=io && !memory->root && !memory->nr &&
        g_hash_table_lookup(lqemu_view_cache,NULL)==memory &&
        g_hash_table_lookup(lqemu_view_cache,get_system_io())==io &&
        io->root==get_system_io() && io->nr==1 &&
        qatomic_load_acquire(&memory->ref)==3 && qatomic_load_acquire(&io->ref)==2;
}
int lq_tcg_retire_global_spaces(LqTcgGlobalSpaces *output)
{
    LqGlobalSpaceRetirement *state=&lq_global_spaces;
    if(!output)return -EINVAL;
    if(!bql_locked())return -EPERM;
    if(state->phase && state->owner!=qemu_get_thread_id())return -EPERM;
    if(first_cpu || current_cpu || lq_tcg_runtime_live_graphs() ||
       !lqemu_inproc_vcpu_exited() || !lqemu_inproc_io_cleanup_synchronized())return -EBUSY;
    if(!state->phase){
        if(!lq_tcg_rcu_retirement_open() ||
           (lq_tcg_runtime_closing() && !lq_tcg_empty_io_cleanup_complete()) ||
           !lq_global_spaces_ready())return -EBUSY;
        state->owner=qemu_get_thread_id();
        state->spaces_barrier.state=state->views_barrier.state=state->cache_barrier.state=state;
        lq_tcg_runtime_begin_closing();
        address_space_destroy(&address_space_memory);
        address_space_destroy(&address_space_io);
        state->progress.spaces=2;state->phase=1;
        call_rcu(&state->spaces_barrier,lq_global_spaces_retired,rcu);
    }
    if(state->phase==1){
        if(!qatomic_load_acquire(&state->spaces_done)){*output=state->progress;return -EAGAIN;}
        if(!QTAILQ_EMPTY(&address_spaces)){*output=state->progress;return -EBUSY;}
        /* Native AS retirement leaves these static descriptors populated.
         * All users and callbacks are gone; erase stale freed pointers. */
        memset(&address_space_memory,0,sizeof(address_space_memory));
        memset(&address_space_io,0,sizeof(address_space_io));
        state->progress.spaces_grace_complete=true;state->phase=2;
    }
    if(state->phase==2){
        if(!lq_global_views_only(lqemu_empty_view,NULL) || !lqemu_view_cache || g_hash_table_size(lqemu_view_cache)!=1 ||
           !lqemu_empty_view || qatomic_load_acquire(&lqemu_empty_view->ref)!=2){*output=state->progress;return -EBUSY;}
        GHashTable *cache=lqemu_view_cache;lqemu_view_cache=NULL;
        g_hash_table_unref(cache);state->progress.cache_released=true;state->phase=3;
    }
    if(state->phase==3){
        FlatView *empty=lqemu_empty_view;
        /* flatview_unref intentionally forbids releasing the permanent
         * rootless view. Only this terminal path may drop that reference. */
        if(!empty || qatomic_cmpxchg(&empty->ref,1,0)!=1){*output=state->progress;return -EBUSY;}
        lqemu_empty_view=NULL;
        call_rcu(empty,lqemu_view_retire,rcu);
        call_rcu(&state->cache_barrier,lq_global_cache_retired,rcu);state->phase=4;
    }
    if(state->phase==4){
        if(!qatomic_load_acquire(&state->cache_done)){*output=state->progress;return -EAGAIN;}
        if(!lq_global_views_finish()){*output=state->progress;return -EBUSY;}
        state->progress.views_grace_complete=true;state->phase=5;
    }
    *output=state->progress;return 0;
}
