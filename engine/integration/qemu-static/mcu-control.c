/* MCU control boundaries and QMP command registration.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "monitor-internal.h"
#include "monitor/qdev.h"
#include "qapi/error.h"
#include "qapi/qapi-init-commands.h"
#include "qapi/qapi-commands-control.h"
#include "qapi/qapi-commands-misc.h"
#include "sysemu/sysemu.h"
#include "sysemu/runstate.h"
#include "sysemu/runstate-action.h"
#include "sysemu/block-backend.h"

NameInfo *qmp_query_name(Error **errp)
{
    NameInfo *result = g_new0(NameInfo, 1);
    result->name = g_strdup(qemu_name);
    return result;
}

void qmp_quit(Error **errp)
{
    shutdown_action = SHUTDOWN_ACTION_POWEROFF;
    qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
}

static bool control_ready(Error **errp)
{
    if (!qemu_system_dump_in_progress()) {
        return true;
    }
    error_setg(errp, "MCU control must wait for the active dump");
    return false;
}

void qmp_stop(Error **errp)
{
    if (!control_ready(errp)) { return; }
    if (!runstate_check(RUN_STATE_INMIGRATE)) {
        vm_stop(RUN_STATE_PAUSED);
        return;
    }
    autostart = false;
}

void qmp_cont(Error **errp)
{
    if (!control_ready(errp)) { return; }
    if (runstate_needs_reset() || runstate_check(RUN_STATE_FINISH_MIGRATE)) {
        error_setg(errp, "MCU cannot resume from its current run state");
        return;
    }
    if (runstate_check(RUN_STATE_SUSPENDED)) { return; }
    /* Block state is still owned by the retained backend. Clear its errors
     * before restarting execution, including errors in asynchronous jobs. */
    BlockBackend *backend = NULL;
    while ((backend = blk_next(backend)) != NULL) {
        blk_iostatus_reset(backend);
    }
    WITH_JOB_LOCK_GUARD() {
        BlockJob *job = NULL;
        while ((job = block_job_next_locked(job)) != NULL) {
            block_job_iostatus_reset_locked(job);
        }
    }
    Error *activation_error = NULL;
    bdrv_activate_all(&activation_error);
    if (activation_error) {
        error_propagate(errp, activation_error);
        return;
    }
    if (!runstate_check(RUN_STATE_INMIGRATE)) {
        vm_start();
        return;
    }
    autostart = true;
}

void qmp_add_client(const char *protocol, const char *fdname,
                    bool has_skipauth, bool skipauth, bool has_tls, bool tls,
                    Error **errp)
{
    /* Do not acquire/consume a named descriptor on an unsupported request. */
    error_setg(errp, "External clients are unavailable in the LQEMU MCU library profile");
}

static void __attribute__((__constructor__)) lqemu_register_control(void)
{
    qmp_init_marshal(&qmp_commands);
    qmp_register_command(&qmp_commands, "device_add", qmp_device_add, 0, 0);
    QTAILQ_INIT(&qmp_cap_negotiation_commands);
    qmp_register_command(&qmp_cap_negotiation_commands, "qmp_capabilities",
                         qmp_marshal_qmp_capabilities, QCO_ALLOW_PRECONFIG, 0);
}
