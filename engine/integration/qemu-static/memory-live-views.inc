/* Exact FlatView membership across current/cache and historical ownership.
 * Composed before the inventory-bound memory engine; no FlatView ABI change.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "exec/memory.h"
#include "exec/memory-internal.h"
#include "runtime_spaces.h"
typedef struct LqLiveMemoryView {
    FlatView *view;
    struct LqLiveMemoryView *next;
} LqLiveMemoryView;
static GMutex lq_views_mutex;
static LqLiveMemoryView *lq_views;
static unsigned lq_views_count,lq_views_created,lq_views_disposed;
static bool lq_views_closed;
static void lq_global_view_created(FlatView *view)
{
    if(qatomic_load_acquire(&lq_views_closed))g_error("memory view created after terminal retirement");
    LqLiveMemoryView *node=g_new0(LqLiveMemoryView,1);node->view=view;
    g_mutex_lock(&lq_views_mutex);
    for(LqLiveMemoryView *p=lq_views;p;p=p->next)g_assert(p->view!=view);
    node->next=lq_views;lq_views=node;++lq_views_count;++lq_views_created;
    g_mutex_unlock(&lq_views_mutex);
}
static void lq_global_view_disposed(FlatView *view)
{
    g_assert(!qatomic_load_acquire(&lq_views_closed));g_mutex_lock(&lq_views_mutex);
    LqLiveMemoryView **slot=&lq_views;while(*slot && (*slot)->view!=view)slot=&(*slot)->next;
    g_assert(*slot);LqLiveMemoryView *node=*slot;*slot=node->next;--lq_views_count;
    g_free(node);++lq_views_disposed;g_mutex_unlock(&lq_views_mutex);
}
static bool lq_global_views_only(FlatView *first,FlatView *second)
{
    g_assert(bql_locked());if(qatomic_load_acquire(&lq_views_closed))return false;
    g_mutex_lock(&lq_views_mutex);bool first_seen=false,second_seen=second==NULL,valid=true;
    for(LqLiveMemoryView *node=lq_views;node;node=node->next){
        if(node->view==first)first_seen=true;
        else if(second && node->view==second)second_seen=true;
        else valid=false;
    }
    valid=valid && first_seen && second_seen;g_mutex_unlock(&lq_views_mutex);return valid;
}
static bool lq_global_views_finish(void)
{
    g_assert(bql_locked());if(qatomic_load_acquire(&lq_views_closed))return true;
    g_mutex_lock(&lq_views_mutex);
    if(lq_views || lq_views_count || lq_views_created!=lq_views_disposed){g_mutex_unlock(&lq_views_mutex);return false;}
    qatomic_store_release(&lq_views_closed,true);g_mutex_unlock(&lq_views_mutex);g_mutex_clear(&lq_views_mutex);return true;
}
int lq_tcg_memory_view_stats(LqTcgMemoryViewStats *out)
{
    if(!out)return -EINVAL;
    if(!bql_locked())return -EPERM;
    if(qatomic_load_acquire(&lq_views_closed)){*out=(LqTcgMemoryViewStats){0,lq_views_created,lq_views_disposed,true};return 0;}
    g_mutex_lock(&lq_views_mutex);*out=(LqTcgMemoryViewStats){lq_views_count,lq_views_created,lq_views_disposed,false};g_mutex_unlock(&lq_views_mutex);return 0;
}
