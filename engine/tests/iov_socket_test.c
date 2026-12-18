/* Real WinSock stream backend for the owned host-I/O algorithm.
 * The adapter maps small test descriptors to sockets, like the production
 * descriptor wrapper does. SPDX-License-Identifier: GPL-3.0-or-later */
#include <winsock2.h>
#include "qemu/iov.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
static SOCKET sockets[2];
static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s (WSA=%d errno=%d)\n", __LINE__, #x, WSAGetLastError(), errno); ++failures; } } while (0)
static ssize_t socket_result(int result) {
    if (result != SOCKET_ERROR) return result;
    int code = WSAGetLastError();
    errno = code == WSAEWOULDBLOCK ? EAGAIN : code == WSAEINTR ? EINTR : EIO;
    return -1;
}
ssize_t qemu_send_wrap(int fd, const void *p, size_t n, int flags) {
    if (fd < 0 || fd > 1 || n > INT_MAX) abort();
    return socket_result(send(sockets[fd], p, (int)n, flags));
}
ssize_t qemu_recv_wrap(int fd, void *p, size_t n, int flags) {
    if (fd < 0 || fd > 1 || n > INT_MAX) abort();
    return socket_result(recv(sockets[fd], p, (int)n, flags));
}
void qemu_hexdump(FILE *f, const char *s, const void *p, size_t n) { (void)f; (void)s; (void)p; (void)n; abort(); }
int main(void) {
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data)) return 1;
    SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in address = {0}; address.sin_family = AF_INET; address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(listener != INVALID_SOCKET);
    CHECK(bind(listener, (struct sockaddr *)&address, sizeof(address)) == 0);
    int len = sizeof(address);
    CHECK(getsockname(listener, (struct sockaddr *)&address, &len) == 0 && listen(listener, 1) == 0);
    sockets[0] = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    CHECK(connect(sockets[0], (struct sockaddr *)&address, sizeof(address)) == 0);
    sockets[1] = accept(listener, NULL, NULL); CHECK(sockets[1] != INVALID_SOCKET);
    unsigned char input[8192], output[8192];
    for (size_t i = 0; i < sizeof(input); ++i) input[i] = (unsigned char)(i * 37 + 19);
    memset(output, 0xff, sizeof(output));
    struct iovec tx[] = {{input, 11}, {input + 11, 0}, {input + 11, 3180}, {input + 3191, sizeof(input) - 3191}};
    struct iovec rx[] = {{output, 3}, {output + 3, 4300}, {output + 4303, sizeof(output) - 4303}};
    CHECK(iov_send(0, tx, 4, 7, sizeof(input) - 14) == (ssize_t)(sizeof(input) - 14));
    CHECK(iov_recv(1, rx, 3, 7, sizeof(output) - 14) == (ssize_t)(sizeof(output) - 14));
    CHECK(memcmp(input + 7, output + 7, sizeof(output) - 14) == 0 && output[0] == 0xff && output[8191] == 0xff);
    u_long nonblocking = 1; CHECK(ioctlsocket(sockets[1], FIONBIO, &nonblocking) == 0);
    CHECK(iov_recv(1, rx, 3, 0, 10) == -1 && errno == EAGAIN);
    CHECK(iov_send(0, tx, 4, 0, 5) == 5);
    // Wait for readable data without relying on a wall-clock sleep.
    fd_set readable; FD_ZERO(&readable); FD_SET(sockets[1], &readable);
    struct timeval timeout = {2, 0}; CHECK(select(0, &readable, NULL, NULL, &timeout) == 1);
    CHECK(iov_recv(1, rx, 3, 0, 20) == 5 && memcmp(output, input, 5) == 0);
    CHECK(iov_recv(99, rx, 3, 0, 0) == 0);
    CHECK(shutdown(sockets[0], SD_SEND) == 0);
    FD_ZERO(&readable); FD_SET(sockets[1], &readable); timeout.tv_sec = 2; timeout.tv_usec = 0;
    CHECK(select(0, &readable, NULL, NULL, &timeout) == 1);
    CHECK(iov_recv(1, rx, 3, 0, 20) == 0);
    closesocket(sockets[0]); closesocket(sockets[1]); closesocket(listener); WSACleanup();
    printf("iov WinSock streams: %d failures\n", failures);
    return failures != 0;
}
