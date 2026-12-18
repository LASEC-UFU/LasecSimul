/* LQEMU MCU memory interface.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Compatibility names/layouts connect the owned runtime to retained consumers.
 */
#ifndef MEMORY_H
#define MEMORY_H
#ifndef CONFIG_USER_ONLY
#include "exec/cpu-common.h"
#include "exec/hwaddr.h"
#include "exec/memattrs.h"
#include "exec/memop.h"
#include "exec/ramlist.h"
#include "qemu/bswap.h"
#include "qemu/int128.h"
#include "qemu/notify.h"
#include "qemu/queue.h"
#include "qemu/range.h"
#include "qemu/rcu.h"
#include "qemu/thread.h"
#include "qom/object.h"
#include "exec/lqemu-memory-types.h"
#include "exec/lqemu-memory-api.h"
#include "exec/lqemu-memory-inline.h"
#endif
#endif
