/* Real endpoint/address contracts, shared by reference and candidate.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/sockets.h"
#include "qapi/error.h"
#include "qapi/qapi-emit-events.h"
typedef struct Monitor { int fd; const char *name; } Monitor;
Monitor *monitor_cur(void);
int monitor_get_fd(Monitor *, const char *, Error **);
Monitor *monitor_set_cur(void *, Monitor *);
int monitor_vprintf(Monitor *, const char *, va_list);
void qapi_event_emit(QAPIEvent event, QDict *qdict) { }
static Monitor *active_monitor;
Monitor *monitor_cur(void) { return active_monitor; }
int monitor_get_fd(Monitor *m, const char *name, Error **errp)
{
    if (strcmp(name, m->name)) { error_setg(errp, "No named descriptor"); return -1; }
    /* Windows dup() does not duplicate a SOCKET. This fixture only tests
     * dispatch/lookup, leaving ownership with its fake monitor. */
    return m->fd;
}
Monitor *monitor_set_cur(void *co, Monitor *m) { abort(); }
int monitor_vprintf(Monitor *m, const char *format, va_list args) { abort(); }

static unsigned checks;
static bool strict;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); abort(); } } while (0)
static SocketAddress *address(const char *text) { return socket_parse(text, &error_abort); }
static void parsed(void)
{
    const char *valid[] = {"127.0.0.1:1234", "[::1]:4321", ":0,ipv4", "localhost:23,ipv4=on,ipv6=off", "unix:C:/Temp/lq-socket", "fd:12"};
    for (unsigned i = 0; i < G_N_ELEMENTS(valid); ++i) {
        SocketAddress *a = address(valid[i]);
        CHECK(a != NULL);
        char *uri = socket_uri(a);
        CHECK(uri != NULL);
        printf("uri %s => %s\n", valid[i], uri);
        g_free(uri); qapi_free_SocketAddress(a);
    }
    const char *bad[] = {"", "localhost", "[::1]", "[::1:2", "host:12,unknown=on", "host:12,to=65536", "host:12,ipv4=perhaps"};
    for (unsigned i = 0; i < G_N_ELEMENTS(bad); ++i) {
        Error *error = NULL;
        SocketAddress *a = socket_parse(bad[i], &error);
        if (i < 4 || strict) CHECK(!a && error);
        else printf("legacy invalid-option result: %s accepted=%u\n", bad[i], a != NULL);
        qapi_free_SocketAddress(a); error_free(error);
    }
    for (unsigned four = 0; four < 3; ++four) for (unsigned six = 0; six < 3; ++six) {
        InetSocketAddress a = {.host = (char *)"127.0.0.1", .port = (char *)"1",
            .has_ipv4 = four != 0, .ipv4 = four == 2, .has_ipv6 = six != 0, .ipv6 = six == 2};
        Error *error = NULL;
        int family = inet_ai_family_from_address(&a, &error);
        if (four == 1 && six == 1) { CHECK(error != NULL); error_free(error); }
        else {
            CHECK(!error);
            int expected = ((four == 2 && six == 2) || (!four && !six)) ? AF_UNSPEC
                : four == 2 || six == 1 ? AF_INET : AF_INET6;
            CHECK(family == expected);
        }
    }
    printf("ok parse/family\n");
}
static void transfer(int sender, int receiver)
{
    uint8_t data[256], got[256];
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = (uint8_t)(i * 29 + 7);
    CHECK(qemu_send_full(sender, data, sizeof(data)) == sizeof(data));
    size_t total = 0;
    while (total < sizeof(got)) {
        ssize_t n = recv(receiver, got + total, sizeof(got) - total, 0);
        CHECK(n > 0); total += n;
    }
    CHECK(!memcmp(data, got, sizeof(data)));
}
static void tcp(bool ipv6, bool announce)
{
    SocketAddress *a = address(ipv6 ? "[::1]:0,ipv6" : "127.0.0.1:0,ipv4");
    int listener = socket_listen(a, 4, &error_abort);
    CHECK(listener >= 0 && fd_is_socket(listener));
    SocketAddress *local = socket_local_address(listener, &error_abort);
    CHECK(local && local->type == SOCKET_ADDRESS_TYPE_INET && atoi(local->u.inet.port) > 0);
    local->u.inet.has_keep_alive = true; local->u.inet.keep_alive = true;
    int client = socket_connect(local, &error_abort);
    CHECK(client >= 0);
    int enabled = 0; socklen_t size = sizeof(enabled);
    CHECK(getsockopt(client, SOL_SOCKET, SO_KEEPALIVE, &enabled, &size) == 0 && enabled);
    int server = qemu_accept(listener, NULL, NULL);
    CHECK(server >= 0);
    CHECK(socket_set_nodelay(client) == 0);
    transfer(client, server); transfer(server, client);
    Monitor m = {client, "test"};
    active_monitor = &m;
    SocketAddress *named = address("fd:test");
    CHECK(socket_connect(named, &error_abort) == client);
    qapi_free_SocketAddress(named);
    active_monitor = NULL;
    char *numeric_text = g_strdup_printf("fd:%d", client);
    SocketAddress *numeric = address(numeric_text);
    CHECK(socket_connect(numeric, &error_abort) == client);
    CHECK(socket_address_parse_named_fd(numeric, &error_abort) == 0);
    qapi_free_SocketAddress(numeric); g_free(numeric_text);
    qemu_close(server); qemu_close(client); qemu_close(listener);
    qapi_free_SocketAddress(local); qapi_free_SocketAddress(a);
    if (announce) printf("ok TCP%u/data/keepalive/named-fd\n", ipv6 ? 6 : 4);
}
static void udp(void)
{
    int server = qemu_socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(server >= 0);
    struct sockaddr_in bind_address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    CHECK(bind(server, (struct sockaddr *)&bind_address, sizeof(bind_address)) == 0);
    SocketAddress *remote = socket_local_address(server, &error_abort), *local = address("127.0.0.1:0,ipv4");
    int client = socket_dgram(remote, local, &error_abort);
    CHECK(client >= 0);
    CHECK(send(client, "udp", 3, 0) == 3);
    struct sockaddr_storage source; socklen_t length = sizeof(source);
    char data[4] = {0};
    CHECK(recvfrom(server, data, 3, 0, (struct sockaddr *)&source, &length) == 3 && !strcmp(data, "udp"));
    CHECK(sendto(server, data, 3, 0, (struct sockaddr *)&source, length) == 3);
    CHECK(recv(client, data, 3, 0) == 3);
    qemu_close(client); qemu_close(server);
    qapi_free_SocketAddress(remote); qapi_free_SocketAddress(local);
    printf("ok UDP/data/local-bind\n");
}
static void unix_socket(void)
{
    char *path = g_strdup_printf("C:/Temp/lq-socket-%lu.sock", (unsigned long)GetCurrentProcessId());
    int listener = unix_listen(path, &error_abort);
    CHECK(listener >= 0);
    int client = unix_connect(path, &error_abort);
    CHECK(client >= 0);
    int server = qemu_accept(listener, NULL, NULL);
    CHECK(server >= 0);
    transfer(client, server);
    socket_listen_cleanup(listener, &error_abort);
    qemu_close(server); qemu_close(client); qemu_close(listener);
    CHECK(access(path, F_OK) < 0);
    listener = unix_listen(path, &error_abort);
    CHECK(listener >= 0);
    qemu_close(listener); // stale socket path, then a new listener on that path
    listener = unix_listen(path, &error_abort);
    CHECK(listener >= 0);
    socket_listen_cleanup(listener, &error_abort);
    qemu_close(listener);
    if (strict) {
        CHECK(g_file_set_contents(path, "keep", 4, NULL));
        Error *error = NULL;
        CHECK(unix_listen(path, &error) < 0 && error);
        error_free(error);
        char *contents = NULL; gsize count;
        CHECK(g_file_get_contents(path, &contents, &count, NULL) && count == 4 && !memcmp(contents, "keep", 4));
        g_free(contents); unlink(path);
    }
    g_free(path);
    printf("ok Unix/data/cleanup\n");
}
static void strict_validation(void)
{
    if (!strict) return;
    const char *ports[] = {"65536", "9999999999999999999999"};
    for (unsigned i = 0; i < G_N_ELEMENTS(ports); ++i) {
        char *text = g_strdup_printf("127.0.0.1:%s,numeric", ports[i]);
        SocketAddress *a = address(text);
        Error *error = NULL;
        CHECK(socket_listen(a, 1, &error) < 0 && error);
        error_free(error); qapi_free_SocketAddress(a); g_free(text);
    }
    InetSocketAddress unchanged = {.host = (char *)"original", .port = (char *)"10"};
    Error *error = NULL;
    CHECK(inet_parse(&unchanged, "[broken", &error) < 0 && error);
    CHECK(!strcmp(unchanged.host, "original") && !strcmp(unchanged.port, "10"));
    error_free(error); error = NULL;
    struct sockaddr_storage storage = {0};
    CHECK(!socket_sockaddr_to_address(&storage, sizeof(storage) + 1, &error) && error);
    error_free(error); error = NULL;
    char *path = NULL;
    int fd = g_file_open_tmp("lq-file-XXXXXX", &path, NULL);
    CHECK(fd >= 0 && !fd_is_socket(fd));
    char *number = g_strdup_printf("fd:%d", fd);
    SocketAddress *a = address(number);
    CHECK(socket_connect(a, &error) < 0 && error);
    error_free(error); error = NULL;
    struct stat info;
    CHECK(fstat(fd, &info) == 0); // invalid borrowed fd must not be closed by validation
    qemu_close(fd); unlink(path); g_free(path); g_free(number); qapi_free_SocketAddress(a);
    printf("ok validation/ownership\n");
}
static void port_range(void)
{
    SocketAddress *a = address("127.0.0.1:0,ipv4");
    int first = socket_listen(a, 1, &error_abort);
    SocketAddress *local = socket_local_address(first, &error_abort);
    unsigned port = atoi(local->u.inet.port);
    local->u.inet.has_to = true; local->u.inet.to = MIN(port + 3, 65535);
    int second = socket_listen(local, 1, &error_abort);
    SocketAddress *next = socket_local_address(second, &error_abort);
    CHECK(atoi(next->u.inet.port) > port && atoi(next->u.inet.port) <= port + 3);
    qemu_close(second); qemu_close(first);
    qapi_free_SocketAddress(next); qapi_free_SocketAddress(local); qapi_free_SocketAddress(a);
    printf("ok occupied-port/range\n");
}
static void dual_and_clone(void)
{
    SocketAddress *both = address(":0,ipv4=on,ipv6=on");
    int listener = socket_listen(both, 2, &error_abort);
    CHECK(listener >= 0);
    SocketAddress *local = socket_local_address(listener, &error_abort);
    for (unsigned family = 0; family < 2; ++family) {
        g_free(local->u.inet.host);
        local->u.inet.host = g_strdup(family ? "::1" : "127.0.0.1");
        local->u.inet.ipv4 = family == 0; local->u.inet.ipv6 = family == 1;
        int client = socket_connect(local, &error_abort);
        int peer = qemu_accept(listener, NULL, NULL);
        CHECK(client >= 0 && peer >= 0);
        transfer(client, peer);
        qemu_close(client); qemu_close(peer);
    }
    qemu_close(listener);
    InetSocketAddress data = {.host = (char *)"example", .port = (char *)"12", .has_to = true, .to = 15,
        .has_keep_alive = true, .keep_alive = true, .has_ipv6 = true, .ipv6 = true};
    SocketAddressLegacy legacy = {.type = SOCKET_ADDRESS_TYPE_INET, .u.inet.data = &data};
    SocketAddress *copy = socket_address_flatten(&legacy);
    CHECK(copy && copy->type == legacy.type && copy->u.inet.host != data.host && !strcmp(copy->u.inet.host, data.host));
    CHECK(copy->u.inet.to == 15 && copy->u.inet.has_to && copy->u.inet.keep_alive && copy->u.inet.has_keep_alive && copy->u.inet.ipv6);
    qapi_free_SocketAddress(copy); qapi_free_SocketAddress(local); qapi_free_SocketAddress(both);
    printf("ok dual-stack/deep-clone\n");
}
int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    strict = argc == 2 && !strcmp(argv[1], "--strict");
    CHECK(socket_init() == 0);
    parsed(); tcp(false, true); tcp(true, true); udp(); unix_socket(); port_range(); dual_and_clone(); strict_validation();
    for (unsigned i = 0; i < 8; ++i) tcp(false, false);
    DWORD before, after;
    CHECK(GetProcessHandleCount(GetCurrentProcess(), &before));
    for (unsigned i = 0; i < 100; ++i) tcp(false, false);
    CHECK(GetProcessHandleCount(GetCurrentProcess(), &after));
    CHECK(before == after);
    printf("ok handles: %lu -> %lu; %u checks\n", (unsigned long)before, (unsigned long)after, checks);
    return 0;
}
