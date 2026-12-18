/* Real WinSock callback mutation, level readiness and owned-event lifetime.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "aio-win32.c"
#include "qapi/error.h"
typedef struct SocketProbe {
    AioContext *context;
    int fd, other, reads, writes;
    unsigned sum;
    bool replace, remove_both;
} SocketProbe;
static void later_read(void *opaque)
{
    SocketProbe *probe = opaque;
    unsigned char byte;
    g_assert_cmpint(recv(probe->fd, &byte, 1, 0), ==, 1);
    ++probe->reads; probe->sum += byte;
}
static void first_read(void *opaque)
{
    SocketProbe *probe = opaque;
    later_read(probe);
    if (probe->remove_both) {
        aio_set_fd_handler(probe->context, probe->other, NULL, NULL, NULL, NULL, NULL);
        aio_set_fd_handler(probe->context, probe->fd, NULL, NULL, NULL, NULL, NULL);
    } else if (probe->replace) {
        aio_set_fd_handler(probe->context, probe->fd, later_read, NULL, NULL, NULL, probe);
    }
}
static void writable(void *opaque) { ++((SocketProbe *)opaque)->writes; }
static void pump(AioContext *context, int *count, int expected)
{
    int64_t deadline = g_get_monotonic_time() + 2000000;
    while (*count < expected && g_get_monotonic_time() < deadline) { aio_poll(context, false); g_usleep(100); }
    if (*count != expected) {
        SocketProbe *probe = container_of(count, SocketProbe, reads);
        AioHandler *handler;
        QLIST_FOREACH(handler, &context->aio_handlers, link) if (handler->opaque == probe) {
            u_long available = 0;
            int status = ioctlsocket(handler->socket, FIONREAD, &available);
            fprintf(stderr, "timeout fd=%d retired=%d probe=%d ready=%u poll=%u event=%lu bytes=%lu status=%d wsa=%d\n",
                    probe->fd, handler->retired, handler->probe, handler->ready, handler->poll.revents,
                    WaitForSingleObject(handler->socket_event, 0), available, status, WSAGetLastError());
        }
    }
    g_assert_cmpint(*count, ==, expected);
}
static void pair_new(int pair[2])
{
    int listener = qemu_socket(AF_INET, SOCK_STREAM, 0);
    g_assert_cmpint(listener, >=, 0);
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    g_assert_cmpint(bind(listener, (struct sockaddr *)&address, sizeof(address)), ==, 0);
    g_assert_cmpint(listen(listener, 1), ==, 0);
    socklen_t size = sizeof(address);
    g_assert_cmpint(getsockname(listener, (struct sockaddr *)&address, &size), ==, 0);
    pair[1] = qemu_socket(AF_INET, SOCK_STREAM, 0);
    g_assert_cmpint(pair[1], >=, 0);
    g_assert_cmpint(connect(pair[1], (struct sockaddr *)&address, size), ==, 0);
    pair[0] = qemu_accept(listener, NULL, NULL);
    g_assert_cmpint(pair[0], >=, 0);
    HANDLE native_listener = (HANDLE)_get_osfhandle(listener);
    g_assert_cmpint(qemu_close(listener), ==, 0);
    DWORD flags;
    g_assert(!GetHandleInformation(native_listener, &flags));
}
static void pair_close(AioContext *context, int pair[2])
{
    aio_set_fd_handler(context, pair[0], NULL, NULL, NULL, NULL, NULL);
    g_assert_cmpint(qemu_close(pair[0]), ==, 0);
    g_assert_cmpint(qemu_close(pair[1]), ==, 0);
    aio_poll(context, false);
}
int main(void)
{
    WSADATA sockets;
    g_assert_cmpint(WSAStartup(MAKEWORD(2, 2), &sockets), ==, 0);
    qemu_init_main_loop(&error_abort);
    AioContext *context = qemu_get_current_aio_context();
    int pair[2]; pair_new(pair);
    SocketProbe probe = { .context = context, .fd = pair[0], .replace = true };
    aio_set_fd_handler(context, pair[0], first_read, NULL, NULL, NULL, &probe);
    g_assert_cmpint(send(pair[1], "abc", 3, 0), ==, 3);
    pump(context, &probe.reads, 3);
    g_assert_cmpint(probe.sum, ==, 'a' + 'b' + 'c');
    puts("ok partial: one-byte reads and replacement preserve pending data");
    pair_close(context, pair);

    int a[2], b[2]; pair_new(a); pair_new(b);
    SocketProbe first = { .context = context, .fd = a[0] };
    SocketProbe second = { .context = context, .fd = b[0], .other = a[0], .remove_both = true };
    aio_set_fd_handler(context, a[0], later_read, writable, NULL, NULL, &first);
    aio_set_fd_handler(context, b[0], first_read, writable, NULL, NULL, &second);
    g_assert_cmpint(send(a[1], "a", 1, 0), ==, 1);
    g_assert_cmpint(send(b[1], "b", 1, 0), ==, 1);
    pump(context, &second.reads, 1);
    for (unsigned i = 0; i < 10; ++i) aio_poll(context, false);
    g_assert_cmpint(first.reads, ==, 0);
    g_assert_cmpint(first.writes, ==, 0);
    g_assert_cmpint(second.writes, ==, 0);
    pair_close(context, a); pair_close(context, b);
    puts("ok removal: self/neighbor removal suppresses stale read/write callbacks");

    /* More than one native WaitForMultipleObjects batch, including notifier. */
    enum { SOCKETS = 64 };
    int pairs[SOCKETS][2]; SocketProbe probes[SOCKETS];
    for (unsigned i = 0; i < SOCKETS; ++i) {
        pair_new(pairs[i]);
        probes[i] = (SocketProbe){ .context = context, .fd = pairs[i][0] };
        aio_set_fd_handler(context, pairs[i][0], later_read, NULL, NULL, NULL, &probes[i]);
        g_assert_cmpint(send(pairs[i][1], "x", 1, 0), ==, 1);
    }
    for (unsigned i = 0; i < SOCKETS; ++i) pump(context, &probes[i].reads, 1);
    for (unsigned i = 0; i < SOCKETS; ++i) pair_close(context, pairs[i]);
    puts("ok capacity: 64 socket events plus the context notifier");

    DWORD baseline, after;
    g_assert(GetProcessHandleCount(GetCurrentProcess(), &baseline));
    for (unsigned i = 0; i < 100; ++i) {
        pair_new(pair);
        probe = (SocketProbe){ .context = context, .fd = pair[0] };
        aio_set_fd_handler(context, pair[0], later_read, NULL, NULL, NULL, &probe);
        g_assert_cmpint(send(pair[1], "y", 1, 0), ==, 1);
        pump(context, &probe.reads, 1);
        pair_close(context, pair);
        g_assert(GetProcessHandleCount(GetCurrentProcess(), &after));
        g_assert_cmpuint(after, <=, baseline);
        printf("handles round=%u value=%lu\n", i, after);
    }
    printf("ok handles: 100 socket lifetimes baseline=%lu after=%lu\n", baseline, after);
    for (unsigned round = 0; round < 7; ++round) {
        for (unsigned i = 0; i < 1000; ++i) aio_poll(context, false);
        int64_t start = g_get_monotonic_time();
        for (unsigned i = 0; i < 100000; ++i) aio_poll(context, false);
        printf("idle round=%u ns_per_poll=%.2f\n", round, (g_get_monotonic_time() - start) / 100.0);
    }
    return 0;
}
