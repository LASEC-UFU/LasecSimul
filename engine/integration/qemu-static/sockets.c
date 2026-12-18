/* Independent socket/address services for the Windows MCU library profile.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/sockets.h"
#include "qapi/error.h"
#include "qapi/clone-visitor.h"
#include "qapi/qapi-visit-sockets.h"
#ifndef _WIN32
#error This implementation targets the Windows MCU library profile
#endif

/* Opaque compatibility calls. The monitor implementation remains a separate
 * dependency; socket/address services need none of its structure or headers. */
typedef struct Monitor Monitor;
Monitor *monitor_cur(void);
int monitor_get_fd(Monitor *, const char *, Error **);

NetworkAddressFamily inet_netfamily(int family)
{
    if (family == AF_INET) return NETWORK_ADDRESS_FAMILY_IPV4;
    if (family == AF_INET6) return NETWORK_ADDRESS_FAMILY_IPV6;
    if (family == AF_UNIX) return NETWORK_ADDRESS_FAMILY_UNIX;
    return NETWORK_ADDRESS_FAMILY_UNKNOWN;
}
bool fd_is_socket(int fd)
{
    int type;
    socklen_t size = sizeof(type);
    return fd >= 0 && getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size) == 0;
}
int inet_ai_family_from_address(InetSocketAddress *a, Error **errp)
{
    if (a->has_ipv4 && !a->ipv4 && a->has_ipv6 && !a->ipv6) {
        error_setg(errp, "IPv4 and IPv6 are both disabled");
        return AF_UNSPEC;
    }
    if (a->has_ipv4 && a->ipv4 && a->has_ipv6 && a->ipv6)
        return !a->host || !*a->host ? AF_INET6 : AF_UNSPEC;
    if ((a->has_ipv4 && a->ipv4) || (a->has_ipv6 && !a->ipv6)) return AF_INET;
    if ((a->has_ipv6 && a->ipv6) || (a->has_ipv4 && !a->ipv4)) return AF_INET6;
    return AF_UNSPEC;
}
static bool lq_socket_number(const char *text, unsigned maximum, unsigned *value)
{
    if (!text || !*text) return false;
    unsigned n = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (*p < '0' || *p > '9' || n > maximum / 10 ||
            (n == maximum / 10 && (unsigned)(*p - '0') > maximum % 10)) return false;
        n = n * 10 + *p - '0';
    }
    *value = n;
    return true;
}
static bool lq_socket_bool(const char *s, bool *value)
{
    if (!s || !strcmp(s, "on") || !strcmp(s, "yes") || !strcmp(s, "true") || !strcmp(s, "1")) { *value = true; return true; }
    if (!strcmp(s, "off") || !strcmp(s, "no") || !strcmp(s, "false") || !strcmp(s, "0")) { *value = false; return true; }
    return false;
}
int inet_parse(InetSocketAddress *address, const char *text, Error **errp)
{
    InetSocketAddress result = {0};
    char **parts = NULL;
    if (!address || !text) goto invalid;
    parts = g_strsplit(text, ",", -1);
    if (!parts[0]) goto invalid;
    char *host = parts[0], *port;
    if (*host == '[') {
        char *end = strchr(++host, ']');
        if (!end || end[1] != ':') goto invalid;
        *end = 0; port = end + 2;
    } else {
        port = strchr(host, ':');
        if (!port || strchr(port + 1, ':')) goto invalid;
        *port++ = 0;
    }
    if (!*port) goto invalid;
    result.host = g_strdup(host); result.port = g_strdup(port);
    for (unsigned i = 1; parts[i]; ++i) {
        char *key = parts[i], *value = strchr(key, '=');
        if (value) *value++ = 0;
        bool enabled;
        if (!strcmp(key, "to")) {
            unsigned n;
            if (!lq_socket_number(value, 65535, &n)) goto invalid;
            result.has_to = true; result.to = n;
        } else {
            if (!lq_socket_bool(value, &enabled)) goto invalid;
            if (!strcmp(key, "ipv4")) { result.has_ipv4 = true; result.ipv4 = enabled; }
            else if (!strcmp(key, "ipv6")) { result.has_ipv6 = true; result.ipv6 = enabled; }
            else if (!strcmp(key, "numeric")) { result.has_numeric = true; result.numeric = enabled; }
            else if (!strcmp(key, "keep-alive")) { result.has_keep_alive = true; result.keep_alive = enabled; }
            else goto invalid;
        }
    }
    g_strfreev(parts);
    *address = result;
    return 0;
invalid:
    g_free(result.host); g_free(result.port); g_strfreev(parts);
    error_setg(errp, "Invalid Internet socket address '%s'", text ? text : "(null)");
    return -1;
}
static struct addrinfo *lq_socket_resolve(InetSocketAddress *a, int type, bool passive, int family, Error **errp)
{
    if (!a || !a->port || !*a->port || (a->has_ipv4 && !a->ipv4 && a->has_ipv6 && !a->ipv6)) {
        error_setg(errp, "Invalid Internet socket family or port"); return NULL;
    }
    unsigned port;
    if (strspn(a->port, "0123456789") == strlen(a->port) && !lq_socket_number(a->port, 65535, &port)) {
        error_setg(errp, "Socket port is out of range"); return NULL;
    }
    struct addrinfo hints = {0}, *answers = NULL;
    int selected = inet_ai_family_from_address(a, errp);
    if (family != AF_UNSPEC && selected != AF_UNSPEC && family != selected &&
        !(a->has_ipv4 && a->ipv4 && a->has_ipv6 && a->ipv6)) {
        error_setg(errp, "Local and remote socket families differ"); return NULL;
    }
    hints.ai_family = family != AF_UNSPEC ? family : selected;
    hints.ai_socktype = type;
    hints.ai_flags = passive ? AI_PASSIVE : 0;
    if (a->has_numeric && a->numeric) hints.ai_flags |= AI_NUMERICHOST | AI_NUMERICSERV;
    int status = getaddrinfo(a->host && *a->host ? a->host : NULL, a->port, &hints, &answers);
    if (status) { error_setg(errp, "Cannot resolve '%s:%s': %s", a->host ? a->host : "", a->port, gai_strerror(status)); return NULL; }
    return answers;
}
int inet_connect_saddr(InetSocketAddress *a, Error **errp)
{
    struct addrinfo *answers = lq_socket_resolve(a, SOCK_STREAM, false, AF_UNSPEC, errp);
    if (!answers) return -1;
    int fd = -1, saved = ECONNREFUSED;
    for (struct addrinfo *p = answers; p; p = p->ai_next) {
        fd = qemu_socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) { saved = errno; continue; }
        int status;
        do { status = connect(fd, p->ai_addr, p->ai_addrlen); } while (status < 0 && errno == EINTR);
        if (!status) {
            if (a->has_keep_alive) {
                int enabled = a->keep_alive;
                if (setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &enabled, sizeof(enabled)) < 0) {
                    saved = errno; qemu_close(fd); fd = -1; continue;
                }
            }
            break;
        }
        saved = errno; qemu_close(fd); fd = -1;
    }
    freeaddrinfo(answers);
    if (fd < 0) error_setg_errno(errp, saved, "Cannot connect Internet socket");
    return fd;
}
static int lq_socket_listen_inet(InetSocketAddress *a, int backlog, Error **errp)
{
    struct addrinfo *answers = lq_socket_resolve(a, SOCK_STREAM, true, AF_UNSPEC, errp);
    if (!answers) return -1;
    unsigned first = 0;
    if (a->has_to && (!lq_socket_number(a->port, 65535, &first) || a->to < first)) {
        freeaddrinfo(answers); error_setg(errp, "Invalid socket port range"); return -1;
    }
    int fd = -1, saved = EADDRNOTAVAIL;
    for (unsigned offset = 0; offset <= (a->has_to ? a->to - first : 0); ++offset) {
        for (struct addrinfo *p = answers; p; p = p->ai_next) {
            struct sockaddr_storage endpoint;
            if (p->ai_addrlen > sizeof(endpoint)) continue;
            memcpy(&endpoint, p->ai_addr, p->ai_addrlen);
            if (offset) {
                if (p->ai_family == AF_INET) ((struct sockaddr_in *)&endpoint)->sin_port = htons(first + offset);
                else ((struct sockaddr_in6 *)&endpoint)->sin6_port = htons(first + offset);
            }
            fd = qemu_socket(p->ai_family, SOCK_STREAM, p->ai_protocol);
            if (fd < 0) { saved = errno; continue; }
            socket_set_fast_reuse(fd);
            if (p->ai_family == AF_INET6) {
                bool allow4 = a->has_ipv4 ? a->ipv4 : !(a->has_ipv6 && a->ipv6);
                int only6 = !allow4;
                if (setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &only6, sizeof(only6)) < 0) {
                    saved = errno; qemu_close(fd); fd = -1; continue;
                }
            }
            if (bind(fd, (struct sockaddr *)&endpoint, p->ai_addrlen) == 0 && listen(fd, backlog) == 0) goto done;
            saved = errno; qemu_close(fd); fd = -1;
        }
    }
done:
    freeaddrinfo(answers);
    if (fd < 0) error_setg_errno(errp, saved, "Cannot listen on Internet socket");
    return fd;
}
static bool lq_socket_prepare_unix(const char *path, Error **errp)
{
    gunichar2 *wide = g_utf8_to_utf16(path, -1, NULL, NULL, NULL);
    if (!wide) { error_setg(errp, "Unix socket path is not UTF-8"); return false; }
    DWORD attributes = GetFileAttributesW((WCHAR *)wide);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        DWORD error = GetLastError(); g_free(wide);
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return true;
        error_setg_win32(errp, error, "Cannot inspect Unix socket path"); return false;
    }
    HANDLE file = CreateFileW((WCHAR *)wide, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    FILE_ATTRIBUTE_TAG_INFO tag;
    bool socket_path = file != INVALID_HANDLE_VALUE && GetFileInformationByHandleEx(file, FileAttributeTagInfo, &tag, sizeof(tag)) &&
                       tag.ReparseTag == IO_REPARSE_TAG_AF_UNIX;
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    if (!socket_path) { g_free(wide); error_setg(errp, "Existing Unix socket path is not a socket"); return false; }
    bool removed = DeleteFileW((WCHAR *)wide);
    DWORD error = GetLastError(); g_free(wide);
    if (!removed) error_setg_win32(errp, error, "Cannot remove existing Unix socket path");
    return removed;
}
static int lq_socket_unix(const char *path, int backlog, bool listener, Error **errp)
{
    struct sockaddr_un address = {0};
    if (!path || !*path || strlen(path) >= sizeof(address.sun_path)) {
        error_setg(errp, "Invalid Unix socket path"); return -1;
    }
    address.sun_family = AF_UNIX;
    memcpy(address.sun_path, path, strlen(path) + 1);
    if (listener && !lq_socket_prepare_unix(path, errp)) return -1;
    int fd = qemu_socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) { error_setg_errno(errp, errno, "Cannot create Unix socket"); return -1; }
    int status = listener ? bind(fd, (struct sockaddr *)&address, sizeof(address))
                          : connect(fd, (struct sockaddr *)&address, sizeof(address));
    bool bound = listener && status == 0;
    if (bound) status = listen(fd, backlog);
    if (status < 0) {
        int saved = errno;
        qemu_close(fd);
        if (bound) unlink(path);
        error_setg_errno(errp, saved, "Cannot %s Unix socket '%s'", listener ? "listen on" : "connect", path);
        return -1;
    }
    return fd;
}
int unix_listen(const char *path, Error **errp) { return lq_socket_unix(path, 1, true, errp); }
int unix_connect(const char *path, Error **errp) { return lq_socket_unix(path, 0, false, errp); }
char *socket_uri(SocketAddress *a)
{
    if (!a) return NULL;
    switch (a->type) {
    case SOCKET_ADDRESS_TYPE_INET:
        return g_strdup_printf("tcp:%s:%s", a->u.inet.host, a->u.inet.port);
    case SOCKET_ADDRESS_TYPE_UNIX: return g_strdup_printf("unix:%s", a->u.q_unix.path);
    case SOCKET_ADDRESS_TYPE_FD: return g_strdup_printf("fd:%s", a->u.fd.str);
    case SOCKET_ADDRESS_TYPE_VSOCK: return g_strdup_printf("vsock:%s:%s", a->u.vsock.cid, a->u.vsock.port);
    default: return NULL;
    }
}
SocketAddress *socket_parse(const char *text, Error **errp)
{
    if (!text) { error_setg(errp, "Missing socket address"); return NULL; }
    SocketAddress *a = g_new0(SocketAddress, 1);
    if (g_str_has_prefix(text, "unix:")) {
        a->type = SOCKET_ADDRESS_TYPE_UNIX;
        if (!text[5]) goto invalid;
        a->u.q_unix.path = g_strdup(text + 5);
    } else if (g_str_has_prefix(text, "fd:")) {
        a->type = SOCKET_ADDRESS_TYPE_FD;
        if (!text[3]) goto invalid;
        a->u.fd.str = g_strdup(text + 3);
    } else if (g_str_has_prefix(text, "vsock:")) {
        a->type = SOCKET_ADDRESS_TYPE_VSOCK;
        char **parts = g_strsplit(text + 6, ":", -1);
        unsigned cid, port;
        bool valid = parts[0] && parts[1] && !parts[2] && lq_socket_number(parts[0], UINT_MAX, &cid) && lq_socket_number(parts[1], UINT_MAX, &port);
        if (valid) { a->u.vsock.cid = g_strdup(parts[0]); a->u.vsock.port = g_strdup(parts[1]); }
        g_strfreev(parts);
        if (!valid) goto invalid;
    } else {
        a->type = SOCKET_ADDRESS_TYPE_INET;
        if (inet_parse(&a->u.inet, g_str_has_prefix(text, "tcp:") ? text + 4 : text, errp) < 0) { qapi_free_SocketAddress(a); return NULL; }
    }
    return a;
invalid:
    qapi_free_SocketAddress(a); error_setg(errp, "Invalid socket address '%s'", text); return NULL;
}
static int lq_socket_fd(const char *name, Error **errp)
{
    Monitor *monitor = monitor_cur();
    int fd;
    if (monitor) fd = monitor_get_fd(monitor, name, errp);
    else {
        unsigned number;
        if (!lq_socket_number(name, INT_MAX, &number)) { error_setg(errp, "Invalid socket descriptor '%s'", name); return -1; }
        fd = number;
    }
    if (fd < 0) return -1;
    if (!fd_is_socket(fd)) {
        error_setg(errp, "Descriptor '%s' is not a socket", name);
        /* A borrowed numeric descriptor must not be closed on validation
         * failure. A monitor lookup returns a newly owned descriptor. */
        if (monitor) qemu_close(fd);
        return -1;
    }
    return fd;
}
int socket_address_parse_named_fd(SocketAddress *a, Error **errp)
{
    if (a->type != SOCKET_ADDRESS_TYPE_FD) return 0;
    int fd = lq_socket_fd(a->u.fd.str, errp);
    if (fd < 0) return -1;
    g_free(a->u.fd.str); a->u.fd.str = g_strdup_printf("%d", fd); return 0;
}
int socket_connect(SocketAddress *a, Error **errp)
{
    switch (a->type) {
    case SOCKET_ADDRESS_TYPE_INET: return inet_connect_saddr(&a->u.inet, errp);
    case SOCKET_ADDRESS_TYPE_UNIX: return unix_connect(a->u.q_unix.path, errp);
    case SOCKET_ADDRESS_TYPE_FD: return lq_socket_fd(a->u.fd.str, errp);
    default: error_setg(errp, "Socket family is not supported on Windows"); return -1;
    }
}
int socket_listen(SocketAddress *a, int num, Error **errp)
{
    switch (a->type) {
    case SOCKET_ADDRESS_TYPE_INET: return lq_socket_listen_inet(&a->u.inet, num, errp);
    case SOCKET_ADDRESS_TYPE_UNIX: return lq_socket_unix(a->u.q_unix.path, num, true, errp);
    case SOCKET_ADDRESS_TYPE_FD: return lq_socket_fd(a->u.fd.str, errp);
    default: error_setg(errp, "Socket family is not supported on Windows"); return -1;
    }
}
SocketAddress *socket_sockaddr_to_address(struct sockaddr_storage *storage, socklen_t size, Error **errp)
{
    if (!storage || size < sizeof(storage->ss_family) || size > sizeof(*storage)) {
        error_setg(errp, "Invalid socket address size"); return NULL;
    }
    SocketAddress *a = g_new0(SocketAddress, 1);
    if ((storage->ss_family == AF_INET && size >= sizeof(struct sockaddr_in)) ||
        (storage->ss_family == AF_INET6 && size >= sizeof(struct sockaddr_in6))) {
        char host[NI_MAXHOST], service[NI_MAXSERV];
        int status = getnameinfo((struct sockaddr *)storage, size, host, sizeof(host), service, sizeof(service), NI_NUMERICHOST | NI_NUMERICSERV);
        if (status) { error_setg(errp, "Cannot format socket address: %s", gai_strerror(status)); g_free(a); return NULL; }
        a->type = SOCKET_ADDRESS_TYPE_INET;
        a->u.inet.host = g_strdup(host); a->u.inet.port = g_strdup(service);
        a->u.inet.has_ipv4 = a->u.inet.has_ipv6 = true;
        a->u.inet.ipv4 = storage->ss_family == AF_INET;
        a->u.inet.ipv6 = storage->ss_family == AF_INET6;
    } else if (storage->ss_family == AF_UNIX && size >= offsetof(struct sockaddr_un, sun_path)) {
        struct sockaddr_un *un = (struct sockaddr_un *)storage;
        size_t available = MIN((size_t)size - offsetof(struct sockaddr_un, sun_path), sizeof(un->sun_path));
        a->type = SOCKET_ADDRESS_TYPE_UNIX;
        a->u.q_unix.path = g_strndup(un->sun_path, available);
    } else { error_setg(errp, "Invalid or unsupported socket address"); g_free(a); return NULL; }
    return a;
}
SocketAddress *socket_local_address(int fd, Error **errp)
{
    struct sockaddr_storage storage;
    socklen_t size = sizeof(storage);
    if (getsockname(fd, (struct sockaddr *)&storage, &size) < 0) { error_setg_errno(errp, errno, "Cannot query socket address"); return NULL; }
    return socket_sockaddr_to_address(&storage, size, errp);
}
void socket_listen_cleanup(int fd, Error **errp)
{
    SocketAddress *a = socket_local_address(fd, errp);
    if (!a) return;
    if (a->type == SOCKET_ADDRESS_TYPE_UNIX && a->u.q_unix.path && *a->u.q_unix.path &&
        unlink(a->u.q_unix.path) < 0 && errno != ENOENT) error_setg_errno(errp, errno, "Cannot remove Unix socket path");
    qapi_free_SocketAddress(a);
}
int socket_dgram(SocketAddress *remote, SocketAddress *local, Error **errp)
{
    if (!remote || remote->type != SOCKET_ADDRESS_TYPE_INET || (local && local->type != SOCKET_ADDRESS_TYPE_INET)) {
        error_setg(errp, "Datagram addresses must be Internet addresses"); return -1;
    }
    struct addrinfo *destinations = lq_socket_resolve(&remote->u.inet, SOCK_DGRAM, false, AF_UNSPEC, errp);
    if (!destinations) return -1;
    int fd = -1, saved = EADDRNOTAVAIL;
    for (struct addrinfo *p = destinations; p; p = p->ai_next) {
        fd = qemu_socket(p->ai_family, SOCK_DGRAM, p->ai_protocol);
        if (fd < 0) { saved = errno; continue; }
        bool bound = !local;
        if (local) {
            Error *error = NULL;
            struct addrinfo *sources = lq_socket_resolve(&local->u.inet, SOCK_DGRAM, true, p->ai_family, &error);
            if (sources) {
                for (struct addrinfo *s = sources; s; s = s->ai_next)
                    if (bind(fd, s->ai_addr, s->ai_addrlen) == 0) { bound = true; break; }
                freeaddrinfo(sources);
            }
            error_free(error);
        }
        if (bound && connect(fd, p->ai_addr, p->ai_addrlen) == 0) break;
        saved = errno; qemu_close(fd); fd = -1;
    }
    freeaddrinfo(destinations);
    if (fd < 0) error_setg_errno(errp, saved, "Cannot connect datagram socket");
    return fd;
}
SocketAddress *socket_address_flatten(SocketAddressLegacy *old)
{
    SocketAddress *a = g_new0(SocketAddress, 1);
    a->type = old->type;
    switch (old->type) {
    case SOCKET_ADDRESS_TYPE_INET: {
        InetSocketAddress *copy = QAPI_CLONE(InetSocketAddress, old->u.inet.data);
        a->u.inet = *copy; g_free(copy); break;
    }
    case SOCKET_ADDRESS_TYPE_UNIX: a->u.q_unix.path = g_strdup(old->u.q_unix.data->path); break;
    case SOCKET_ADDRESS_TYPE_FD: a->u.fd.str = g_strdup(old->u.fd.data->str); break;
    case SOCKET_ADDRESS_TYPE_VSOCK:
        a->u.vsock.cid = g_strdup(old->u.vsock.data->cid); a->u.vsock.port = g_strdup(old->u.vsock.data->port); break;
    default: g_free(a); return NULL;
    }
    return a;
}
