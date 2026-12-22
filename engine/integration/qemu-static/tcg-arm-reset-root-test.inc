/* Native reset semantics and terminal singleton disposal.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_reset.h"
#include "hw/core/resetcontainer.h"
#include "hw/resettable.h"
gpointer *__real_g_ptr_array_free(GPtrArray *,gboolean);
gpointer *__wrap_g_ptr_array_free(GPtrArray *,gboolean);
static void *reset_watched_array;
static unsigned reset_array_releases,reset_order[4],reset_order_count;
gpointer *__wrap_g_ptr_array_free(GPtrArray *array,gboolean free_segment)
{
    if(array==reset_watched_array){CHECK(free_segment);++reset_array_releases;}
    return __real_g_ptr_array_free(array,free_segment);
}
static void reset_record(void *opaque)
{
    CHECK(reset_order_count<4);reset_order[reset_order_count++]=*(unsigned *)opaque;
}
static void *reset_root_foreign(void *unused)
{
    unsigned count=77;bql_lock();CHECK(lq_tcg_retire_reset_root(&count)==-EPERM && count==77);bql_unlock();return NULL;
}
static void reset_root_complete(void)
{
    unsigned count=77;CHECK(lq_tcg_retire_reset_root(NULL)==-EINVAL);
    CHECK(lq_tcg_retire_reset_root(&count)==-EPERM && count==77);
    QemuThread thread;qemu_thread_create(&thread,"reset-root-foreign",reset_root_foreign,NULL,QEMU_THREAD_JOINABLE);qemu_thread_join(&thread);
    bql_lock();Object *root=lq_tcg_reset_root_peek();CHECK(root && !lq_tcg_reset_root_closed());
    LqTcgResetContainerView view={0};lq_tcg_reset_container_view(RESETTABLE_CONTAINER(root),&view);
    CHECK(view.entries==1 && !view.reset_count && !view.hold_pending && !view.exit_pending && lq_tcg_rom_reset_ready());
    /* Exercise actual recursive Resettable propagation and borrowed ownership. */
    Object *parent=object_new(TYPE_RESETTABLE_CONTAINER),*child=object_new(TYPE_RESETTABLE_CONTAINER);
    resettable_container_add(RESETTABLE_CONTAINER(parent),child);CHECK(qatomic_read(&child->ref)==1);
    resettable_assert_reset(parent,RESET_TYPE_COLD);lq_tcg_reset_container_view(RESETTABLE_CONTAINER(child),&view);CHECK(view.reset_count==1);
    resettable_release_reset(parent,RESET_TYPE_COLD);lq_tcg_reset_container_view(RESETTABLE_CONTAINER(child),&view);CHECK(!view.reset_count);
    object_unref(parent);CHECK(qatomic_read(&child->ref)==1);object_unref(child);
    /* Legacy registrations must preserve order, duplicates and native last-match removal. */
    unsigned one=1,two=2;qemu_register_reset(reset_record,&one);qemu_register_reset(reset_record,&two);qemu_register_reset(reset_record,&one);
    CHECK(lq_tcg_retire_reset_root(&count)==-EBUSY && count==77);
    CHECK(lq_tcg_reset_root_peek()==root && !lq_tcg_reset_root_closed());
    qemu_devices_reset(RESET_TYPE_COLD);CHECK(reset_order_count==3 && reset_order[0]==1 && reset_order[1]==2 && reset_order[2]==1);
    qemu_unregister_reset(reset_record,&one);reset_order_count=0;qemu_devices_reset(RESET_TYPE_COLD);
    CHECK(reset_order_count==2 && reset_order[0]==1 && reset_order[1]==2);
    qemu_unregister_reset(reset_record,&two);qemu_unregister_reset(reset_record,&one);
    Object *rom_handler=lq_tcg_rom_reset_object();CHECK(rom_handler);
    object_ref(rom_handler);CHECK(lq_tcg_retire_reset_root(&count)==-EBUSY && count==77);
    CHECK(lq_tcg_reset_root_peek()==root && lq_tcg_rom_reset_object()==rom_handler && qatomic_read(&rom_handler->ref)==2);object_unref(rom_handler);
    resettable_assert_reset(rom_handler,RESET_TYPE_COLD);CHECK(lq_tcg_retire_reset_root(&count)==-EBUSY && count==77);resettable_release_reset(rom_handler,RESET_TYPE_COLD);
    object_ref(root);CHECK(lq_tcg_retire_reset_root(&count)==-EBUSY && count==77);
    CHECK(lq_tcg_reset_root_peek()==root && qatomic_read(&root->ref)==2);object_unref(root);
    Object *extra=object_new("container");object_property_add_child(root,"terminal-extra",extra);object_unref(extra);
    CHECK(lq_tcg_retire_reset_root(&count)==-EBUSY && count==77);object_unparent(extra);
    resettable_assert_reset(root,RESET_TYPE_COLD);CHECK(lq_tcg_retire_reset_root(&count)==-EBUSY && count==77);resettable_release_reset(root,RESET_TYPE_COLD);
    lq_tcg_reset_container_view(RESETTABLE_CONTAINER(root),&view);CHECK(view.entries==1 && !view.reset_count);
    CHECK(lq_tcg_rom_reset_object()==rom_handler);
    qatomic_set(&watched_free[7],(uintptr_t)rom_handler);qatomic_set(&observed_free[7],0);
    reset_watched_array=view.array;reset_array_releases=0;qatomic_set(&watched_free[6],(uintptr_t)root);qatomic_set(&observed_free[6],0);
    CHECK(lq_tcg_retire_reset_root(&count)==0 && count==2);
    CHECK(lq_tcg_reset_root_closed() && !lq_tcg_reset_root_peek());
    CHECK(qatomic_read(&observed_free[6])==1);CHECK(qatomic_read(&observed_free[7])==1);CHECK(reset_array_releases==1);
    CHECK(lq_tcg_retire_reset_root(&count)==0 && count==2 && reset_array_releases==1);
    #if LQ_PROBE_LATE_RESET
    qemu_devices_reset(RESET_TYPE_COLD);CHECK(false);
    #endif
    bql_unlock();puts("ARM reset root: objects=2 root=1 romHandler=1 array=1 pin=refused handlerPin=refused handlerActive=refused entries=refused children=refused active=refused owner=checked order=121/12 borrowed=1 recursive=1 closed=1 repeat=1");
}
