/* Root sequencing independent of the test fixture.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "runtime_roots.h"
#include "runtime_machine.h"
#include "runtime_reset.h"
#include "runtime_physmem.h"
int lq_tcg_runtime_roots_prepare(LqTcgRuntimeRoots *state)
{
    if(!state)return -EINVAL;
    if(!bql_locked())return -EPERM;
    return lq_tcg_retire_global_spaces(&state->spaces);
}
int lq_tcg_runtime_roots_finish(LqTcgRuntimeRoots *state)
{
    if(!state)return -EINVAL;
    if(!bql_locked())return -EPERM;
    if(!state->shutdown_complete || !state->io_joined || !lq_tcg_terminal_runtime_released())return -EBUSY;
    int status=lq_tcg_retire_global_regions(&state->regions);if(status)return status;
    status=lq_tcg_retire_machine(&state->machine);if(status)return status;
    status=lq_tcg_retire_reset_root(&state->reset);if(status)return status;
    #if LQ_TCG_RETIRE_QOM_ROOTS
    status=lq_tcg_retire_qom_roots(&state->qom);if(status)return status;
    #if LQ_TCG_SEAL_QOM_INSTANCES
    status=lq_tcg_retire_unassigned_region(&state->unassigned);if(status)return status;
    status=lq_tcg_seal_qom_instances(&state->instances);if(status)return status;
    #if LQ_TCG_INVENTORY_QOM_TYPES
    #if defined(LQ_TCG_RETIRE_QOM_PROPERTIES) && LQ_TCG_RETIRE_QOM_PROPERTIES
    return lq_tcg_retire_qom_properties(&state->types);
    #else
    return lq_tcg_inventory_qom_types(&state->types);
    #endif
    #else
    return 0;
    #endif
    #else
    return 0;
    #endif
    #else
    return 0;
    #endif
}
