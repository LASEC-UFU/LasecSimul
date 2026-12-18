/* External object introspection/mutation is excluded from the MCU profile.
 * The internal object model remains available to device construction.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-qom.h"
#include "qapi/qapi-commands-qdev.h"

static void unavailable(Error **errp)
{
    error_setg(errp, "QOM control is unavailable in the LQEMU MCU library profile");
}

ObjectPropertyInfoList *qmp_qom_list(const char *path, Error **errp)
{ unavailable(errp); return NULL; }
QObject *qmp_qom_get(const char *path, const char *property, Error **errp)
{ unavailable(errp); return NULL; }
void qmp_qom_set(const char *path, const char *property, QObject *value, Error **errp)
{ unavailable(errp); }
ObjectTypeInfoList *qmp_qom_list_types(const char *implements, bool has_abstract,
                                    bool abstract, Error **errp)
{ unavailable(errp); return NULL; }
ObjectPropertyInfoList *qmp_qom_list_properties(const char *typename, Error **errp)
{ unavailable(errp); return NULL; }
ObjectPropertyInfoList *qmp_device_list_properties(const char *typename, Error **errp)
{ unavailable(errp); return NULL; }
void qmp_object_add(ObjectOptions *options, Error **errp)
{ unavailable(errp); }
void qmp_object_del(const char *id, Error **errp)
{ unavailable(errp); }
