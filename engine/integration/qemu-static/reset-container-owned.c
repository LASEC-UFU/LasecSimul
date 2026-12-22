/* Owned borrowed-object reset collection and array lifecycle.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "hw/resettable.h"
#include "hw/core/resetcontainer.h"
#include "runtime_reset.h"
struct ResettableContainer {
    Object parent;
    ResettableState reset_state;
    GPtrArray *children;
};
OBJECT_DEFINE_SIMPLE_TYPE_WITH_INTERFACES(ResettableContainer,resettable_container,
    RESETTABLE_CONTAINER,OBJECT,{ TYPE_RESETTABLE_INTERFACE },{ })
void resettable_container_add(ResettableContainer *container,Object *object)
{
    (void)INTERFACE_CHECK(void,object,TYPE_RESETTABLE_INTERFACE);
    g_ptr_array_add(container->children,object);
}
void resettable_container_remove(ResettableContainer *container,Object *object)
{ g_ptr_array_remove(container->children,object); }
static ResettableState *resettable_container_get_state(Object *object)
{ return &RESETTABLE_CONTAINER(object)->reset_state; }
static void resettable_container_child_foreach(Object *object,
    ResettableChildCallback callback,void *opaque,ResetType type)
{
    ResettableContainer *container=RESETTABLE_CONTAINER(object);
    unsigned count=container->children->len;
    for(unsigned i=0;i<count;++i){
        callback(g_ptr_array_index(container->children,i),opaque,type);
        assert(container->children->len==count);
    }
}
static void resettable_container_init(Object *object)
{ RESETTABLE_CONTAINER(object)->children=g_ptr_array_new(); }
static void resettable_container_finalize(Object *object)
{
    ResettableContainer *container=RESETTABLE_CONTAINER(object);
    /* Entries are borrowed, so release the collection without unrefing them. */
    g_ptr_array_free(container->children,true);container->children=NULL;
}
static void resettable_container_class_init(ObjectClass *object_class,void *opaque)
{
    ResettableClass *reset=RESETTABLE_CLASS(object_class);
    reset->get_state=resettable_container_get_state;
    reset->child_foreach=resettable_container_child_foreach;
}
void lq_tcg_reset_container_view(ResettableContainer *container,LqTcgResetContainerView *view)
{
    assert(container && view);
    *view=(LqTcgResetContainerView){.entries=container->children->len,
        .reset_count=container->reset_state.count,.hold_pending=container->reset_state.hold_phase_pending,
        .exit_pending=container->reset_state.exit_phase_in_progress,.array=container->children};
}
