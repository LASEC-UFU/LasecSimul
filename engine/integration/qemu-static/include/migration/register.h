/* Private serializer callbacks for the MCU library.
 * Every consumer must be rebuilt with this representation.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef LQEMU_SERIALIZER_REGISTER_H
#define LQEMU_SERIALIZER_REGISTER_H

#include <stdbool.h>
#include <stdint.h>
#include "qemu/typedefs.h"
#include "hw/vmstate-if.h"

typedef int LqemuLoadRecord(QEMUFile *, void *, int);
typedef int LqemuOpenRecord(QEMUFile *, void *, Error **);
typedef int LqemuCloseRecord(void *);
typedef int LqemuPrepareRecord(void *, Error **);
typedef int LqemuWriteRecord(QEMUFile *, void *);
typedef void LqemuSaveRecord(QEMUFile *, void *);
typedef void LqemuReleaseRecord(void *);
typedef void LqemuPendingRecord(void *, uint64_t *, uint64_t *);
typedef bool LqemuRecordPredicate(void *);
typedef int LqemuResumeRecord(MigrationState *, void *);

typedef struct SaveVMHandlers {
    LqemuLoadRecord *load_state;
    LqemuOpenRecord *load_setup;
    LqemuCloseRecord *load_cleanup;
    LqemuPrepareRecord *save_prepare;
    LqemuOpenRecord *save_setup;
    LqemuSaveRecord *save_state;
    LqemuWriteRecord *save_live_iterate;
    LqemuWriteRecord *save_live_complete_precopy;
    LqemuWriteRecord *save_live_complete_postcopy;
    LqemuReleaseRecord *save_cleanup;
    LqemuPendingRecord *state_pending_exact;
    LqemuPendingRecord *state_pending_estimate;
    LqemuRecordPredicate *is_active;
    LqemuRecordPredicate *is_active_iterate;
    LqemuRecordPredicate *has_postcopy;
    LqemuResumeRecord *resume_prepare;
    LqemuRecordPredicate *switchover_ack_needed;
} SaveVMHandlers;

int register_savevm_live(const char *id, uint32_t instance, int version,
                         const SaveVMHandlers *callbacks, void *context);
void unregister_savevm(VMStateIf *owner, const char *id, void *context);

#endif
