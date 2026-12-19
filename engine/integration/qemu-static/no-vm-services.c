/* SPDX-License-Identifier: GPL-3.0-or-later */
/* MCU execution has no virtual-machine balloon or host crypto devices. */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-machine.h"
#include "qapi/qapi-commands-cryptodev.h"
#include "qapi/qapi-commands-stats.h"

static void unavailable(Error **errp)
{
    error_setg(errp, "VM balloon/cryptodev/stats services are unavailable in the LQEMU MCU library profile");
}

BalloonInfo *qmp_query_balloon(Error **errp)
{
    unavailable(errp);
    return NULL;
}

void qmp_balloon(int64_t value, Error **errp)
{
    unavailable(errp);
}

QCryptodevInfoList *qmp_query_cryptodev(Error **errp)
{
    unavailable(errp);
    return NULL;
}

StatsResultList *qmp_query_stats(StatsFilter *arg, Error **errp)
{
    unavailable(errp);
    return NULL;
}

StatsSchemaList *qmp_query_stats_schemas(bool has_provider, StatsProvider provider, Error **errp)
{
    unavailable(errp);
    return NULL;
}
