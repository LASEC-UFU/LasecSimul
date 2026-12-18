/* Physical root declarations used by the LQEMU MCU integration.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ADDRESS_SPACES_H
#define LQEMU_ADDRESS_SPACES_H
#include "qemu/typedefs.h"
#ifndef CONFIG_USER_ONLY
extern AddressSpace address_space_memory;
extern AddressSpace address_space_io;
MemoryRegion *get_system_memory(void);
MemoryRegion *get_system_io(void);
#endif
#endif
