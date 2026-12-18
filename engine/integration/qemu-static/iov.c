/* Independently implemented fragmented-buffer operations for static MCUs.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_IOV_STANDALONE
#include "qemu/osdep.h"
#include "qemu/cutils.h"
#endif
#include "qemu/iov.h"
#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#ifdef LQEMU_IOV_TEST_HOST
extern ssize_t qemu_send_wrap(int, const void *, size_t, int);
extern ssize_t qemu_recv_wrap(int, void *, size_t, int);
extern void qemu_hexdump(FILE *, const char *, const void *, size_t);
#define send qemu_send_wrap
#define recv qemu_recv_wrap
#endif

static void lq_iov_require(bool ok) { if (!ok) abort(); }
static void *lq_iov_alloc(size_t n) {
    void *p = n ? malloc(n) : NULL;
    lq_iov_require(!n || p != NULL);
    return p;
}
static unsigned lq_iov_start(const struct iovec *v, unsigned count, size_t *offset) {
    unsigned at = 0;
    while (at < count && *offset >= v[at].iov_len) { *offset -= v[at].iov_len; ++at; }
    return at;
}
size_t iov_size(const struct iovec *v, unsigned count) {
    size_t n = 0;
    for (unsigned i = 0; i < count; ++i) { lq_iov_require(v[i].iov_len <= SIZE_MAX - n); n += v[i].iov_len; }
    return n;
}
static size_t lq_iov_transfer(const struct iovec *v, unsigned count, size_t offset, void *buffer, size_t bytes, int op, int fill) {
    size_t done = 0;
    unsigned at = lq_iov_start(v, count, &offset);
    while (at < count && done < bytes) {
        size_t n = v[at].iov_len - offset;
        if (n > bytes - done) n = bytes - done;
        if (n) {
            unsigned char *segment = (unsigned char *)v[at].iov_base + offset;
            if (op == 0) memcpy((unsigned char *)buffer + done, segment, n);
            if (op == 1) memcpy(segment, (const unsigned char *)buffer + done, n);
            if (op == 2) memset(segment, fill, n);
        }
        done += n; ++at; offset = 0;
    }
    return done;
}
size_t iov_from_buf_full(const struct iovec *v, unsigned c, size_t o, const void *b, size_t n) { return lq_iov_transfer(v, c, o, (void *)b, n, 1, 0); }
size_t iov_to_buf_full(const struct iovec *v, unsigned c, size_t o, void *b, size_t n) { return lq_iov_transfer(v, c, o, b, n, 0, 0); }
size_t iov_from_buf(const struct iovec *v, unsigned c, size_t o, const void *b, size_t n) { return iov_from_buf_full(v, c, o, b, n); }
size_t iov_to_buf(const struct iovec *v, unsigned c, size_t o, void *b, size_t n) { return iov_to_buf_full(v, c, o, b, n); }
size_t iov_memset(const struct iovec *v, unsigned c, size_t o, int f, size_t n) { return lq_iov_transfer(v, c, o, NULL, n, 2, f); }
unsigned iov_copy(struct iovec *dst, unsigned cap, const struct iovec *v, unsigned count, size_t offset, size_t bytes) {
    unsigned out = 0, at = lq_iov_start(v, count, &offset);
    if (!bytes && cap && at < count) {
        dst[0].iov_base = (unsigned char *)v[at].iov_base + offset; dst[0].iov_len = 0;
        return 1;
    }
    while (at < count && out < cap && bytes) {
        size_t n = v[at].iov_len - offset;
        if (n > bytes) n = bytes;
        if (n) { dst[out].iov_base = (unsigned char *)v[at].iov_base + offset; dst[out++].iov_len = n; }
        bytes -= n; offset = 0; ++at;
    }
    return out;
}
size_t iov_discard_front_undoable(struct iovec **v, unsigned *count, size_t bytes, IOVDiscardUndo *undo) {
    size_t done = 0;
    if (undo) undo->modified_iov = NULL;
    while (*count && (bytes || (*v)->iov_len == 0)) {
        struct iovec *item = *v;
        if (bytes < item->iov_len) {
            if (undo) { undo->modified_iov = item; undo->orig = *item; }
            item->iov_base = (unsigned char *)item->iov_base + bytes;
            item->iov_len -= bytes; done += bytes; break;
        }
        done += item->iov_len; bytes -= item->iov_len; ++*v; --*count;
    }
    return done;
}
size_t iov_discard_back_undoable(struct iovec *v, unsigned *count, size_t bytes, IOVDiscardUndo *undo) {
    size_t done = 0;
    if (undo) undo->modified_iov = NULL;
    while (*count && (bytes || v[*count - 1].iov_len == 0)) {
        struct iovec *item = &v[*count - 1];
        if (bytes < item->iov_len) {
            if (undo) { undo->modified_iov = item; undo->orig = *item; }
            item->iov_len -= bytes; done += bytes; break;
        }
        done += item->iov_len; bytes -= item->iov_len; --*count;
    }
    return done;
}
size_t iov_discard_front(struct iovec **v, unsigned *c, size_t n) { return iov_discard_front_undoable(v, c, n, NULL); }
size_t iov_discard_back(struct iovec *v, unsigned *c, size_t n) { return iov_discard_back_undoable(v, c, n, NULL); }
void iov_discard_undo(IOVDiscardUndo *undo) { if (undo->modified_iov) *undo->modified_iov = undo->orig; }

void qemu_iovec_init(QEMUIOVector *q, int hint) {
    lq_iov_require(hint >= 0 && (size_t)hint <= SIZE_MAX / sizeof(struct iovec));
    memset(q, 0, sizeof(*q)); q->nalloc = hint;
    q->iov = lq_iov_alloc((size_t)hint * sizeof(*q->iov));
}
void qemu_iovec_init_external(QEMUIOVector *q, struct iovec *v, int count) {
    lq_iov_require(count >= 0);
    q->iov = v; q->niov = count; q->nalloc = -1; q->size = iov_size(v, (unsigned)count);
}
void qemu_iovec_init_buf(QEMUIOVector *q, const void *buffer, size_t bytes) {
    q->iov = &q->local_iov; q->niov = 1; q->nalloc = -1;
    q->local_iov.iov_base = (void *)buffer; q->local_iov.iov_len = bytes;
}
void *qemu_iovec_buf(QEMUIOVector *q) { lq_iov_require(q->iov == &q->local_iov && q->nalloc == -1); return q->local_iov.iov_base; }
void qemu_iovec_add(QEMUIOVector *q, void *base, size_t bytes) {
    lq_iov_require(q->nalloc >= 0 && q->niov >= 0 && bytes <= SIZE_MAX - q->size);
    if (q->niov == q->nalloc) {
        size_t capacity = (size_t)q->nalloc + (size_t)q->nalloc / 2 + 4;
        lq_iov_require(capacity <= INT_MAX && capacity <= SIZE_MAX / sizeof(*q->iov));
        void *p = realloc(q->iov, capacity * sizeof(*q->iov)); lq_iov_require(p != NULL);
        q->iov = p; q->nalloc = (int)capacity;
    }
    q->iov[q->niov].iov_base = base; q->iov[q->niov++].iov_len = bytes; q->size += bytes;
}
size_t qemu_iovec_concat_iov(QEMUIOVector *q, struct iovec *v, unsigned count, size_t offset, size_t bytes) {
    size_t done = 0;
    unsigned at = lq_iov_start(v, count, &offset);
    while (at < count && done < bytes) {
        size_t n = v[at].iov_len - offset;
        if (n > bytes - done) n = bytes - done;
        if (n) qemu_iovec_add(q, (unsigned char *)v[at].iov_base + offset, n);
        done += n; ++at; offset = 0;
    }
    return done;
}
void qemu_iovec_concat(QEMUIOVector *d, QEMUIOVector *s, size_t o, size_t n) { (void)qemu_iovec_concat_iov(d, s->iov, (unsigned)s->niov, o, n); }
struct iovec *qemu_iovec_slice(QEMUIOVector *q, size_t offset, size_t bytes, size_t *head, size_t *tail, int *count) {
    lq_iov_require(offset <= q->size && bytes <= q->size - offset);
    unsigned at = 0, last = 0;
    size_t end = offset + bytes;
    /* A slice retains empty descriptors at its start boundary; ordinary
     * byte-copy cursors may skip them. The caller observes the slice shape. */
    while (offset && at < (unsigned)q->niov) {
        if (offset < q->iov[at].iov_len) break;
        offset -= q->iov[at++].iov_len;
    }
    while (end && last < (unsigned)q->niov) {
        if (end < q->iov[last].iov_len) break;
        end -= q->iov[last++].iov_len;
    }
    *head = offset;
    *tail = end ? q->iov[last].iov_len - end : 0;
    *count = (int)(last - at) + (end != 0);
    return q->iov ? q->iov + at : NULL;
}
int qemu_iovec_subvec_niov(QEMUIOVector *q, size_t offset, size_t bytes) { size_t h, t; int n; qemu_iovec_slice(q, offset, bytes, &h, &t, &n); return n; }
void qemu_iovec_init_slice(QEMUIOVector *q, QEMUIOVector *source, size_t offset, size_t bytes) {
    size_t head, tail; int count;
    struct iovec *part = qemu_iovec_slice(source, offset, bytes, &head, &tail, &count);
    if (count == 1) qemu_iovec_init_buf(q, (unsigned char *)part[0].iov_base + head, bytes);
    else { qemu_iovec_init(q, count); (void)qemu_iovec_concat_iov(q, part, (unsigned)count, head, bytes); }
}
bool qemu_iovec_is_zero(QEMUIOVector *q, size_t offset, size_t bytes) {
    lq_iov_require(offset <= q->size && bytes <= q->size - offset);
    unsigned at = lq_iov_start(q->iov, (unsigned)q->niov, &offset);
    while (at < (unsigned)q->niov && bytes) {
        size_t n = q->iov[at].iov_len - offset;
        if (n > bytes) n = bytes;
        const unsigned char *p = (const unsigned char *)q->iov[at].iov_base;
        for (size_t i = 0; i < n; ++i) if (p[offset + i]) return false;
        bytes -= n; offset = 0; ++at;
    }
    return true;
}
void qemu_iovec_destroy(QEMUIOVector *q) { if (q->nalloc >= 0) free(q->iov); memset(q, 0, sizeof(*q)); }
void qemu_iovec_reset(QEMUIOVector *q) { lq_iov_require(q->nalloc >= 0); q->niov = 0; q->size = 0; }
size_t qemu_iovec_to_buf(QEMUIOVector *q, size_t o, void *b, size_t n) { return iov_to_buf(q->iov, (unsigned)q->niov, o, b, n); }
size_t qemu_iovec_from_buf(QEMUIOVector *q, size_t o, const void *b, size_t n) { return iov_from_buf(q->iov, (unsigned)q->niov, o, b, n); }
size_t qemu_iovec_memset(QEMUIOVector *q, size_t o, int f, size_t n) { return iov_memset(q->iov, (unsigned)q->niov, o, f, n); }
ssize_t qemu_iovec_compare(QEMUIOVector *a, QEMUIOVector *b) {
    lq_iov_require(a->size == b->size && a->niov == b->niov);
    size_t offset = 0;
    for (int i = 0; i < a->niov; ++i) {
        lq_iov_require(a->iov[i].iov_len == b->iov[i].iov_len);
        const unsigned char *x = a->iov[i].iov_base, *y = b->iov[i].iov_base;
        for (size_t j = 0; j < a->iov[i].iov_len; ++j) if (x[j] != y[j]) { lq_iov_require(offset + j <= PTRDIFF_MAX); return (ssize_t)(offset + j); }
        offset += a->iov[i].iov_len;
    }
    return -1;
}
typedef struct LqIovSpan { uintptr_t base; size_t bytes; int index; } LqIovSpan;
static int lq_iov_order(const void *a, const void *b) {
    const LqIovSpan *x = a, *y = b;
    return x->base < y->base ? -1 : x->base > y->base ? 1 : x->index < y->index ? -1 : x->index > y->index;
}
void qemu_iovec_clone(QEMUIOVector *dst, const QEMUIOVector *src, void *buffer) {
    size_t n = (size_t)src->niov;
    lq_iov_require(n <= SIZE_MAX / sizeof(LqIovSpan));
    LqIovSpan *spans = lq_iov_alloc(n * sizeof(*spans));
    void **mapped = lq_iov_alloc(n * sizeof(*mapped));
    for (size_t i = 0; i < n; ++i) { spans[i].base = (uintptr_t)src->iov[i].iov_base; spans[i].bytes = src->iov[i].iov_len; spans[i].index = (int)i; }
    if (n) qsort(spans, n, sizeof(*spans), lq_iov_order);
    uintptr_t group = 0, end = 0; size_t packed = 0;
    for (size_t i = 0; i < n; ++i) {
        LqIovSpan *s = &spans[i];
        lq_iov_require(s->bytes <= UINTPTR_MAX - s->base);
        if (!i) group = end = s->base;
        if (s->base > end) { packed += (size_t)(end - group); group = end = s->base; }
        mapped[s->index] = (unsigned char *)buffer + packed + (s->base - group);
        if (s->base + s->bytes > end) end = s->base + s->bytes;
    }
    for (size_t i = 0; i < n; ++i) qemu_iovec_add(dst, mapped[i], src->iov[i].iov_len);
    free(mapped); free(spans);
}
void qemu_iovec_discard_back(QEMUIOVector *q, size_t bytes) { unsigned count = (unsigned)q->niov; size_t original = q->size; size_t removed = iov_discard_back(q->iov, &count, bytes); q->size = original - removed; q->niov = (int)count; }

#if !defined(LQEMU_IOV_STANDALONE) || defined(LQEMU_IOV_TEST_HOST)
ssize_t iov_send_recv_with_flags(int fd, int flags, const struct iovec *v, unsigned count, size_t offset, size_t bytes, bool sending) {
    size_t size = iov_size(v, count);
    lq_iov_require(offset <= size && bytes <= size - offset && bytes <= PTRDIFF_MAX);
    if (!bytes) return 0;
    size_t done = 0;
#if defined(_WIN32) || defined(LQEMU_IOV_TEST_HOST)
    unsigned at = lq_iov_start(v, count, &offset);
#endif
    while (done < bytes) {
        ssize_t result;
#if !defined(_WIN32) && !defined(LQEMU_IOV_TEST_HOST)
        /* POSIX supports a native scatter/gather request. Only descriptors
         * are copied; payload stays in caller storage. */
        struct iovec local[32];
        struct iovec *parts = count <= 32 ? local : lq_iov_alloc((size_t)count * sizeof(*parts));
        unsigned used = iov_copy(parts, count <= 32 ? 32 : count, v, count, offset + done, bytes - done);
        struct msghdr msg = {0}; msg.msg_iov = parts; msg.msg_iovlen = used;
        result = sending ? sendmsg(fd, &msg, flags) : recvmsg(fd, &msg, flags);
        int saved_errno = errno;
        if (parts != local) free(parts);
        errno = saved_errno;
#else
        /* The Windows descriptor wrappers transfer one contiguous span.
         * Continue short transfers without copying or allocating payload. */
        while (at < count && offset == v[at].iov_len) { ++at; offset = 0; }
        lq_iov_require(at < count);
        size_t n = v[at].iov_len - offset;
        if (n > bytes - done) n = bytes - done;
        if (n > INT_MAX) n = INT_MAX;
        unsigned char *p = (unsigned char *)v[at].iov_base + offset;
        result = sending ? send(fd, (const void *)p, n, flags) : recv(fd, (void *)p, n, flags);
#endif
        if (result < 0 && errno == EINTR) continue;
        if (result < 0) {
            bool blocked = errno == EAGAIN;
#ifdef EWOULDBLOCK
            blocked |= errno == EWOULDBLOCK;
#endif
            return blocked && done ? (ssize_t)done : -1;
        }
        if (!result) return (ssize_t)done;
        done += (size_t)result;
#if defined(_WIN32) || defined(LQEMU_IOV_TEST_HOST)
        offset += (size_t)result;
#endif
    }
    return (ssize_t)done;
}
ssize_t iov_send_recv(int fd, const struct iovec *v, unsigned c, size_t o, size_t n, bool s) { return iov_send_recv_with_flags(fd, 0, v, c, o, n, s); }
void iov_hexdump(const struct iovec *v, unsigned count, FILE *file, const char *prefix, size_t limit) {
    size_t size = iov_size(v, count); if (size > limit) size = limit;
    void *buffer = lq_iov_alloc(size);
    iov_to_buf(v, count, 0, buffer, size); qemu_hexdump(file, prefix, buffer, size); free(buffer);
}
#endif
