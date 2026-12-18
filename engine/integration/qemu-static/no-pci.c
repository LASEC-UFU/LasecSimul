/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The MCU has no PCI topology. Preserve the empty QMP enumeration. */
#include "qemu/osdep.h"
#include "qapi/qapi-commands-pci.h"

PciInfoList *qmp_query_pci(Error **errp)
{
    return NULL;
}
