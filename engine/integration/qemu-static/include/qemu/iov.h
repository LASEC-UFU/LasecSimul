/* Fragmented-buffer interface for the static MCU profile.
 * Independent implementation. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_IOV_H
#define LQEMU_IOV_H
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#ifdef LQEMU_IOV_STANDALONE
struct iovec { void *iov_base; size_t iov_len; };
typedef ptrdiff_t ssize_t;
#endif

size_t iov_size(const struct iovec *, unsigned);
size_t iov_from_buf_full(const struct iovec *, unsigned, size_t, const void *, size_t);
size_t iov_to_buf_full(const struct iovec *, unsigned, size_t, void *, size_t);
size_t iov_from_buf(const struct iovec *, unsigned, size_t, const void *, size_t);
size_t iov_to_buf(const struct iovec *, unsigned, size_t, void *, size_t);
size_t iov_memset(const struct iovec *, unsigned, size_t, int, size_t);
unsigned iov_copy(struct iovec *, unsigned, const struct iovec *, unsigned, size_t, size_t);
typedef struct IOVDiscardUndo { struct iovec *modified_iov; struct iovec orig; } IOVDiscardUndo;
size_t iov_discard_front(struct iovec **, unsigned *, size_t);
size_t iov_discard_back(struct iovec *, unsigned *, size_t);
size_t iov_discard_front_undoable(struct iovec **, unsigned *, size_t, IOVDiscardUndo *);
size_t iov_discard_back_undoable(struct iovec *, unsigned *, size_t, IOVDiscardUndo *);
void iov_discard_undo(IOVDiscardUndo *);

/* These fields and the embedded-size overlay are the existing caller ABI.
 * Owned descriptor arrays use nalloc >= 0; external/embedded arrays use -1. */
typedef struct QEMUIOVector {
    struct iovec *iov;
    int niov;
    union {
        struct { int nalloc; struct iovec local_iov; };
        struct { char lq_padding[sizeof(int) + offsetof(struct iovec, iov_len)]; size_t size; };
    };
} QEMUIOVector;
#define QEMU_IOVEC_INIT_BUF(self, buffer, length) \
    { .iov = &(self).local_iov, .niov = 1, .nalloc = -1, .local_iov = { .iov_base = (void *)(buffer), .iov_len = (length) } }
void qemu_iovec_init_buf(QEMUIOVector *, const void *, size_t);
void *qemu_iovec_buf(QEMUIOVector *);
void qemu_iovec_init(QEMUIOVector *, int);
void qemu_iovec_init_external(QEMUIOVector *, struct iovec *, int);
void qemu_iovec_init_slice(QEMUIOVector *, QEMUIOVector *, size_t, size_t);
struct iovec *qemu_iovec_slice(QEMUIOVector *, size_t, size_t, size_t *, size_t *, int *);
int qemu_iovec_subvec_niov(QEMUIOVector *, size_t, size_t);
void qemu_iovec_add(QEMUIOVector *, void *, size_t);
void qemu_iovec_concat(QEMUIOVector *, QEMUIOVector *, size_t, size_t);
size_t qemu_iovec_concat_iov(QEMUIOVector *, struct iovec *, unsigned, size_t, size_t);
bool qemu_iovec_is_zero(QEMUIOVector *, size_t, size_t);
void qemu_iovec_destroy(QEMUIOVector *);
void qemu_iovec_reset(QEMUIOVector *);
size_t qemu_iovec_to_buf(QEMUIOVector *, size_t, void *, size_t);
size_t qemu_iovec_from_buf(QEMUIOVector *, size_t, const void *, size_t);
size_t qemu_iovec_memset(QEMUIOVector *, size_t, int, size_t);
ssize_t qemu_iovec_compare(QEMUIOVector *, QEMUIOVector *);
void qemu_iovec_clone(QEMUIOVector *, const QEMUIOVector *, void *);
void qemu_iovec_discard_back(QEMUIOVector *, size_t);
#if !defined(LQEMU_IOV_STANDALONE) || defined(LQEMU_IOV_TEST_HOST)
ssize_t iov_send_recv_with_flags(int, int, const struct iovec *, unsigned, size_t, size_t, bool);
ssize_t iov_send_recv(int, const struct iovec *, unsigned, size_t, size_t, bool);
#define iov_send(fd, vec, count, offset, bytes) iov_send_recv(fd, vec, count, offset, bytes, true)
#define iov_recv(fd, vec, count, offset, bytes) iov_send_recv(fd, vec, count, offset, bytes, false)
void iov_hexdump(const struct iovec *, unsigned, FILE *, const char *, size_t);
#endif
#endif
