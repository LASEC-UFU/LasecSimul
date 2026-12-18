/* Flat-buffer and descriptor-lifetime oracle.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/iov.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
static int failures;
#define CHECK(x) do { if (!(x)) { if (failures++ < 16) fprintf(stderr, "%d: %s\n", __LINE__, #x); } } while (0)
static uint32_t random_state = 91263;
static unsigned random_value(void) { random_state = random_state * 1664525u + 1013904223u; return random_state; }
#ifdef LQ_IOV_REFERENCE
extern size_t ref_iov_to_buf_full(const struct iovec *, unsigned, size_t, void *, size_t);
extern size_t ref_iov_from_buf_full(const struct iovec *, unsigned, size_t, const void *, size_t);
extern size_t ref_iov_memset(const struct iovec *, unsigned, size_t, int, size_t);
extern unsigned ref_iov_copy(struct iovec *, unsigned, const struct iovec *, unsigned, size_t, size_t);
extern size_t ref_iov_discard_front_undoable(struct iovec **, unsigned *, size_t, IOVDiscardUndo *);
extern size_t ref_iov_discard_back_undoable(struct iovec *, unsigned *, size_t, IOVDiscardUndo *);
extern void ref_iov_discard_undo(IOVDiscardUndo *);
extern void ref_qemu_iovec_init(QEMUIOVector *, int);
extern void ref_qemu_iovec_add(QEMUIOVector *, void *, size_t);
extern void ref_qemu_iovec_init_external(QEMUIOVector *, struct iovec *, int);
extern void ref_qemu_iovec_destroy(QEMUIOVector *);
extern void ref_qemu_iovec_init_slice(QEMUIOVector *, QEMUIOVector *, size_t, size_t);
extern struct iovec *ref_qemu_iovec_slice(QEMUIOVector *, size_t, size_t, size_t *, size_t *, int *);
extern bool ref_qemu_iovec_is_zero(QEMUIOVector *, size_t, size_t);
extern void ref_qemu_iovec_clone(QEMUIOVector *, const QEMUIOVector *, void *);
extern ssize_t ref_qemu_iovec_compare(QEMUIOVector *, QEMUIOVector *);
extern ssize_t ref_iov_send_recv_with_flags(int, int, const struct iovec *, unsigned, size_t, size_t, bool);
/* Controlled host stream backend; native sockets have a separate fixture. */
static bool io_active;
static size_t io_step, io_left, io_at;
static int io_ending;
static bool io_interrupt;
static unsigned io_zero_returns;
static unsigned char io_sink[128];
static ssize_t io_transfer(int fd, void *p, size_t n, int flags, bool sending) {
    if (!io_active || fd != 7 || flags != 0) abort();
    if (io_interrupt) { io_interrupt = false; errno = EINTR; return -1; }
    if (!io_left) {
        // Stop a legacy no-progress loop after observing a repeated EOF.
        if (!io_ending && ++io_zero_returns > 1) { errno = EIO; return -1; }
        errno = io_ending; return io_ending ? -1 : 0;
    }
    if (n > io_left) n = io_left;
    if (n > io_step) n = io_step;
    if (sending) memcpy(io_sink + io_at, p, n);
    else for (size_t i = 0; i < n; ++i) ((unsigned char *)p)[i] = (unsigned char)(io_at + i);
    io_left -= n; io_at += n;
    return (ssize_t)n;
}
ssize_t qemu_send_wrap(int fd, const void *p, size_t n, int f) { return io_transfer(fd, (void *)p, n, f, true); }
ssize_t qemu_recv_wrap(int fd, void *p, size_t n, int f) { return io_transfer(fd, p, n, f, false); }
void qemu_hexdump(FILE *f, const char *s, const void *p, size_t n) { (void)f; (void)s; (void)p; (void)n; abort(); }
bool buffer_is_zero_ool(const void *p, size_t n) { const unsigned char *b = p; for (size_t i = 0; i < n; ++i) if (b[i]) return false; return true; }
#endif
static void same_view(const struct iovec *a, unsigned na, const struct iovec *b, unsigned nb) {
    CHECK(na == nb);
    if (na == nb) for (unsigned i = 0; i < na; ++i) CHECK(a[i].iov_base == b[i].iov_base && a[i].iov_len == b[i].iov_len);
}
int main(void) {
    unsigned char arena[1024], flat[512], out[512], reference[512];
    struct iovec v[24], sliced[24], ref_sliced[24], discarded[24], ref_discarded[24];
    for (unsigned trial = 0; trial < 1000; ++trial) {
        unsigned count = random_value() % 23 + 1;
        size_t total = 0, position = 0;
        memset(arena, 0xa5, sizeof(arena));
        for (unsigned i = 0; i < count; ++i) {
            position += random_value() % 4;
            v[i].iov_base = arena + position; v[i].iov_len = random_value() % 17;
            position += v[i].iov_len; total += v[i].iov_len;
        }
        for (size_t i = 0; i < total; ++i) flat[i] = (unsigned char)(i * 17 + trial);
        CHECK(iov_size(v, count) == total);
        CHECK(iov_from_buf(v, count, 0, flat, total) == total);
        size_t offset = total ? random_value() % (total + 1) : 0;
        size_t bytes = random_value() % 300;
        size_t used = bytes < total - offset ? bytes : total - offset;
        memset(out, 0x33, sizeof(out)); memset(reference, 0x33, sizeof(reference));
        CHECK(iov_to_buf(v, count, offset, out, bytes) == used);
        CHECK(memcmp(out, flat + offset, used) == 0 && out[used] == 0x33);
#ifdef LQ_IOV_REFERENCE
        CHECK(ref_iov_to_buf_full(v, count, offset, reference, bytes) == used);
        CHECK(memcmp(out, reference, sizeof(out)) == 0);
#endif
        unsigned nview = iov_copy(sliced, 24, v, count, offset, bytes);
        CHECK(iov_size(sliced, nview) == used);
#ifdef LQ_IOV_REFERENCE
        unsigned nr = ref_iov_copy(ref_sliced, 24, v, count, offset, bytes);
        if (nview != nr) fprintf(stderr, "copy shape trial=%u bytes=%zu offset=%zu ours=%u ref=%u\n", trial, bytes, offset, nview, nr);
        same_view(sliced, nview, ref_sliced, nr);
#else
        (void)ref_sliced;
#endif
        for (unsigned back = 0; back < 2; ++back) {
            memcpy(discarded, v, sizeof(v)); memcpy(ref_discarded, v, sizeof(v));
            struct iovec *begin = discarded, *ref_begin = ref_discarded;
            unsigned nc = count, rc = count;
            IOVDiscardUndo undo;
            size_t removed = back ? iov_discard_back_undoable(begin, &nc, bytes, &undo) : iov_discard_front_undoable(&begin, &nc, bytes, &undo);
            CHECK(removed == (bytes < total ? bytes : total));
            CHECK(iov_size(begin, nc) == total - removed);
#ifdef LQ_IOV_REFERENCE
            IOVDiscardUndo ref_undo;
            size_t rr = back ? ref_iov_discard_back_undoable(ref_begin, &rc, bytes, &ref_undo) : ref_iov_discard_front_undoable(&ref_begin, &rc, bytes, &ref_undo);
            if (nc != rc || begin - discarded != ref_begin - ref_discarded) fprintf(stderr, "discard shape trial=%u back=%u bytes=%zu total=%zu ours=%u ref=%u\n", trial, back, bytes, total, nc, rc);
            CHECK(rr == removed && begin - discarded == ref_begin - ref_discarded);
            same_view(begin, nc, ref_begin, rc);
            ref_iov_discard_undo(&ref_undo);
#else
            (void)rc; (void)ref_begin;
#endif
            iov_discard_undo(&undo);
            same_view(v, count, discarded, count);
        }
        QEMUIOVector dynamic, external, sub;
        qemu_iovec_init(&dynamic, 0);
        for (unsigned i = 0; i < count; ++i) qemu_iovec_add(&dynamic, v[i].iov_base, v[i].iov_len);
        CHECK(dynamic.size == total && dynamic.niov == (int)count);
        qemu_iovec_init_external(&external, v, (int)count);
        CHECK(qemu_iovec_compare(&dynamic, &external) == -1);
        used = total - offset;
        if (used) used = random_value() % (used + 1);
        qemu_iovec_init_slice(&sub, &dynamic, offset, used);
        CHECK(sub.size == used);
        CHECK(qemu_iovec_to_buf(&sub, 0, out, used) == used && memcmp(out, flat + offset, used) == 0);
#ifdef LQ_IOV_REFERENCE
        QEMUIOVector ref_external, ref_sub;
        ref_qemu_iovec_init_external(&ref_external, v, (int)count);
        size_t head, tail, ref_head, ref_tail; int nslice, ref_nslice;
        struct iovec *part = qemu_iovec_slice(&external, offset, used, &head, &tail, &nslice);
        struct iovec *ref_part = ref_qemu_iovec_slice(&ref_external, offset, used, &ref_head, &ref_tail, &ref_nslice);
        bool same_pointer = !part || !ref_part ? part == ref_part : part - external.iov == ref_part - ref_external.iov;
        if (head != ref_head || tail != ref_tail || nslice != ref_nslice || !same_pointer)
            fprintf(stderr, "slice trial=%u o=%zu n=%zu total=%zu ours=%zu/%zu/%d ref=%zu/%zu/%d\n", trial, offset, used, total, head, tail, nslice, ref_head, ref_tail, ref_nslice);
        CHECK(head == ref_head && tail == ref_tail && nslice == ref_nslice && same_pointer);
        ref_qemu_iovec_init_slice(&ref_sub, &ref_external, offset, used);
        CHECK(sub.size == ref_sub.size);
        CHECK(ref_qemu_iovec_is_zero(&ref_sub, 0, used) == qemu_iovec_is_zero(&sub, 0, used));
        ref_qemu_iovec_destroy(&ref_sub);
#endif
        qemu_iovec_destroy(&sub);
        CHECK(iov_memset(v, count, offset, 0, used) == used);
        CHECK(qemu_iovec_is_zero(&external, offset, used));
        CHECK(iov_to_buf(v, count, 0, out, total) == total);
        memset(flat + offset, 0, used); CHECK(memcmp(flat, out, total) == 0);
        qemu_iovec_reset(&dynamic); CHECK(dynamic.niov == 0 && dynamic.size == 0);
        qemu_iovec_destroy(&dynamic);
    }
    /* Unsorted overlapping spans must retain alias relationships in a clone. */
    struct iovec overlap[] = {{arena + 20, 20}, {arena, 30}, {arena + 15, 40}, {arena + 80, 10}};
    QEMUIOVector source, cloned;
    unsigned char buffer[128]; memset(buffer, 0x69, sizeof(buffer));
    qemu_iovec_init_external(&source, overlap, 4); qemu_iovec_init(&cloned, 4);
    qemu_iovec_clone(&cloned, &source, buffer);
    CHECK(cloned.iov[0].iov_base == buffer + 20 && cloned.iov[1].iov_base == buffer);
    CHECK(cloned.iov[2].iov_base == buffer + 15 && cloned.iov[3].iov_base == buffer + 55);
    CHECK(buffer[0] == 0x69); // clone describes layout; callers fill the new storage
#ifdef LQ_IOV_REFERENCE
    QEMUIOVector ref_clone; unsigned char ref_buffer[128]; memset(ref_buffer, 0x69, sizeof(ref_buffer));
    ref_qemu_iovec_init(&ref_clone, 4); ref_qemu_iovec_clone(&ref_clone, &source, ref_buffer);
    for (int i = 0; i < 4; ++i) CHECK((unsigned char *)cloned.iov[i].iov_base - buffer == (unsigned char *)ref_clone.iov[i].iov_base - ref_buffer);
    CHECK(memcmp(buffer, ref_buffer, sizeof(buffer)) == 0);
    ref_qemu_iovec_destroy(&ref_clone);
    for (unsigned trial = 0; trial < 200; ++trial) {
        struct iovec spans[8];
        for (unsigned i = 0; i < 8; ++i) { spans[i].iov_base = arena + random_value() % 64; spans[i].iov_len = random_value() % 33; }
        qemu_iovec_init_external(&source, spans, 8);
        QEMUIOVector candidate;
        qemu_iovec_init(&candidate, 8); ref_qemu_iovec_init(&ref_clone, 8);
        memset(buffer, 0x69, sizeof(buffer)); memset(ref_buffer, 0x69, sizeof(ref_buffer));
        qemu_iovec_clone(&candidate, &source, buffer); ref_qemu_iovec_clone(&ref_clone, &source, ref_buffer);
        for (int i = 0; i < 8; ++i) {
            CHECK(candidate.iov[i].iov_len == ref_clone.iov[i].iov_len);
            CHECK((unsigned char *)candidate.iov[i].iov_base - buffer == (unsigned char *)ref_clone.iov[i].iov_base - ref_buffer);
        }
        CHECK(memcmp(buffer, ref_buffer, sizeof(buffer)) == 0);
        if (candidate.iov[7].iov_len) ((unsigned char *)candidate.iov[7].iov_base)[0] ^= 1;
        CHECK(qemu_iovec_compare(&candidate, &ref_clone) == ref_qemu_iovec_compare(&candidate, &ref_clone));
        qemu_iovec_destroy(&candidate); ref_qemu_iovec_destroy(&ref_clone);
    }
#endif
    qemu_iovec_destroy(&cloned);
    QEMUIOVector embedded = QEMU_IOVEC_INIT_BUF(embedded, arena, 13);
    CHECK(embedded.size == 13 && qemu_iovec_buf(&embedded) == arena);
    qemu_iovec_discard_back(&embedded, 3); CHECK(embedded.size == 10);
    qemu_iovec_destroy(&embedded);
#if defined(LQ_IOV_REFERENCE) && defined(LQEMU_IOV_TEST_HOST)
    for (unsigned mode = 0; mode < 7; ++mode) for (unsigned sending = 0; sending < 2; ++sending) {
        unsigned char memory[32], original[32], expected[32], expected_sink[128];
        for (size_t i = 0; i < sizeof(memory); ++i) memory[i] = original[i] = (unsigned char)(i + 71);
        struct iovec net[] = {{memory, 7}, {memory + 7, 9}, {memory + 16, 16}};
        size_t available = mode == 3 || mode == 5 ? 0 : mode == 2 || mode == 6 ? 5 : 32;
        io_active = true; io_at = 0; io_step = mode ? 3 : 100; io_left = available;
        io_ending = mode == 5 ? 0 : mode == 6 ? EIO : EAGAIN; io_interrupt = mode == 4;
        io_zero_returns = 0;
        memset(io_sink, 0, sizeof(io_sink));
        ssize_t before = ref_iov_send_recv_with_flags(7, 0, net, 3, 3, 23, sending != 0);
        unsigned ref_zero_returns = io_zero_returns;
        memcpy(expected, memory, sizeof(memory)); memcpy(expected_sink, io_sink, sizeof(io_sink));
        memcpy(memory, original, sizeof(memory)); io_at = 0; io_left = available; io_interrupt = mode == 4;
        io_zero_returns = 0;
        memset(io_sink, 0, sizeof(io_sink));
        ssize_t after = iov_send_recv_with_flags(7, 0, net, 3, 3, 23, sending != 0);
        if (mode == 5) CHECK(after == 0 && io_zero_returns == 1 && ref_zero_returns == (sending ? 2u : 1u));
        else {
            if (before != after) fprintf(stderr, "host transfer mode=%u sending=%u ref=%td own=%td\n", mode, sending, before, after);
            CHECK(before == after);
        }
        CHECK(memcmp(memory, expected, sizeof(memory)) == 0 && memcmp(io_sink, expected_sink, sizeof(io_sink)) == 0);
    }
    io_active = false;
#endif
    printf("iov: %d failures\n", failures);
    return failures != 0;
}
