/* Descriptor-backed generic register bank. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_REGISTER_BANK_H
#define LQEMU_REGISTER_BANK_H
#include "lqemu/chip.h"
#include "lqemu/memory.h"
typedef struct LqRegisterBank LqRegisterBank;
/* Owns its bus and register storage; the immutable descriptor may be released
 * after creation. Only generic registers are instantiated, no IP side effects. */
LqRegisterBank *lq_register_bank_create(const LqChipView *, const char *peripheral);
/* Attach to an existing physical bus. The bus must outlive the bank; destroy
 * detaches its device/registers before releasing their storage. Other mappings
 * are preserved. A failed attachment installs no device or register bindings. */
LqRegisterBank *lq_register_bank_attach(LqMemory *, const LqChipView *, const char *peripheral);
void lq_register_bank_destroy(LqRegisterBank *);
LqMemory *lq_register_bank_memory(LqRegisterBank *);
uint32_t lq_register_bank_base(const LqRegisterBank *);
void lq_register_bank_reset(LqRegisterBank *);
#endif
