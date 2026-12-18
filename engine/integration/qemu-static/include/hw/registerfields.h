/* Compatibility declarations for MCU register models. New implementation.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_REGISTERFIELDS_H
#define LQEMU_REGISTERFIELDS_H
#include "lqemu/field.h"

/* Public identifiers and byte-to-register indexing are caller contracts. */
#define REG8(name, address) enum { A_##name = (address), R_##name = (address) / sizeof(uint8_t) };
#define REG16(name, address) enum { A_##name = (address), R_##name = (address) / sizeof(uint16_t) };
#define REG32(name, address) enum { A_##name = (address), R_##name = (address) / sizeof(uint32_t) };
#define REG64(name, address) enum { A_##name = (address), R_##name = (address) / sizeof(uint64_t) };
#define FIELD(reg, name, start, width) enum { R_##reg##_##name##_SHIFT = (start), R_##reg##_##name##_LENGTH = (width), R_##reg##_##name##_MASK = LQ_FIELD_MASK_CONST(start, width) };
#define SHARED_FIELD(name, start, width) enum { name##_SHIFT = (start), name##_LENGTH = (width), name##_MASK = LQ_FIELD_MASK_CONST(start, width) };

/* Typed bit-field literals retain the compiler's constant-overflow warning.
 * The temporary sequences value evaluation before storage evaluation and each
 * operand is evaluated once. GNU expressions belong only to this QEMU facade;
 * the engine helpers above are ordinary C11 and also build with MSVC. */
#define LQ_UFIELD_PUT(type, storage, start, width, value) \
    ({ const uint64_t lq_inserted_ = ((struct { uint64_t lq_bits : (width); }){ .lq_bits = (value) }).lq_bits; \
       (type)lq_field_deposit((type)(storage), (start), (width), lq_inserted_); })
#define LQ_SFIELD_PUT(type, storage, start, width, value) \
    ({ const int64_t lq_inserted_ = ((struct { int64_t lq_bits : (width); }){ .lq_bits = (value) }).lq_bits; \
       (type)lq_field_deposit((type)(storage), (start), (width), (uint64_t)lq_inserted_); })

#define FIELD_EX8(s, r, f) ((uint8_t)lq_field_extract((uint8_t)(s), R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH))
#define FIELD_EX16(s, r, f) ((uint16_t)lq_field_extract((uint16_t)(s), R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH))
#define FIELD_EX32(s, r, f) ((uint32_t)lq_field_extract((uint32_t)(s), R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH))
#define FIELD_EX64(s, r, f) lq_field_extract((uint64_t)(s), R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH)
#define FIELD_SEX8(s, r, f) ((int8_t)lq_field_signed((uint8_t)(s), R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH))
#define FIELD_SEX16(s, r, f) ((int16_t)lq_field_signed((uint16_t)(s), R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH))
#define FIELD_SEX32(s, r, f) ((int32_t)lq_field_signed((uint32_t)(s), R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH))
#define FIELD_SEX64(s, r, f) lq_field_signed((uint64_t)(s), R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH)
#define FIELD_DP8(s, r, f, v) LQ_UFIELD_PUT(uint8_t, s, R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH, v)
#define FIELD_DP16(s, r, f, v) LQ_UFIELD_PUT(uint16_t, s, R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH, v)
#define FIELD_DP32(s, r, f, v) LQ_UFIELD_PUT(uint32_t, s, R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH, v)
#define FIELD_DP64(s, r, f, v) LQ_UFIELD_PUT(uint64_t, s, R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH, v)
#define FIELD_SDP8(s, r, f, v) LQ_SFIELD_PUT(uint8_t, s, R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH, v)
#define FIELD_SDP16(s, r, f, v) LQ_SFIELD_PUT(uint16_t, s, R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH, v)
#define FIELD_SDP32(s, r, f, v) LQ_SFIELD_PUT(uint32_t, s, R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH, v)
#define FIELD_SDP64(s, r, f, v) LQ_SFIELD_PUT(uint64_t, s, R_##r##_##f##_SHIFT, R_##r##_##f##_LENGTH, v)
#define ARRAY_FIELD_EX32(a, r, f) FIELD_EX32((a)[R_##r], r, f)
#define ARRAY_FIELD_EX64(a, r, f) FIELD_EX64((a)[R_##r], r, f)
#define ARRAY_FIELD_DP32(a, r, f, v) do { __auto_type lq_target_ = &(a)[R_##r]; *lq_target_ = FIELD_DP32(*lq_target_, r, f, v); } while (0);
#define ARRAY_FIELD_DP64(a, r, f, v) do { __auto_type lq_target_ = &(a)[R_##r]; *lq_target_ = FIELD_DP64(*lq_target_, r, f, v); } while (0);

#define SHARED_FIELD_EX8(s, f) ((uint8_t)lq_field_extract((uint8_t)(s), f##_SHIFT, f##_LENGTH))
#define SHARED_FIELD_EX16(s, f) ((uint16_t)lq_field_extract((uint16_t)(s), f##_SHIFT, f##_LENGTH))
#define SHARED_FIELD_EX32(s, f) ((uint32_t)lq_field_extract((uint32_t)(s), f##_SHIFT, f##_LENGTH))
#define SHARED_FIELD_EX64(s, f) lq_field_extract((uint64_t)(s), f##_SHIFT, f##_LENGTH)
#define SHARED_FIELD_DP8(s, f, v) LQ_UFIELD_PUT(uint8_t, s, f##_SHIFT, f##_LENGTH, v)
#define SHARED_FIELD_DP16(s, f, v) LQ_UFIELD_PUT(uint16_t, s, f##_SHIFT, f##_LENGTH, v)
#define SHARED_FIELD_DP32(s, f, v) LQ_UFIELD_PUT(uint32_t, s, f##_SHIFT, f##_LENGTH, v)
#define SHARED_FIELD_DP64(s, f, v) LQ_UFIELD_PUT(uint64_t, s, f##_SHIFT, f##_LENGTH, v)
#define SHARED_ARRAY_FIELD_EX32(a, index, f) SHARED_FIELD_EX32((a)[index], f)
#define SHARED_ARRAY_FIELD_EX64(a, index, f) SHARED_FIELD_EX64((a)[index], f)
#define SHARED_ARRAY_FIELD_DP32(a, index, f, v) do { __auto_type lq_target_ = &(a)[index]; *lq_target_ = SHARED_FIELD_DP32(*lq_target_, f, v); } while (0);
#define SHARED_ARRAY_FIELD_DP64(a, index, f, v) do { __auto_type lq_target_ = &(a)[index]; *lq_target_ = SHARED_FIELD_DP64(*lq_target_, f, v); } while (0);
#endif
