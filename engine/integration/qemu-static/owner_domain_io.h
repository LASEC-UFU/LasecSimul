/* Private M-profile preservation across non-exception I/O deoptimization.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_OWNER_DOMAIN_IO_H
#define LQ_OWNER_DOMAIN_IO_H
bool lq_test_owner_syndrome_capture(CPUState *,uint32_t *);
void lq_test_owner_syndrome_restore(CPUState *,uint32_t);
#endif
