/* Host readiness adapter for the Windows MCU library.
 * Independently implemented: per-socket WinSock events, GLib handle polling,
 * and visitor-counted retirement. MCU virtual events remain a separate engine.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "block/aio.h"
#include "block/block.h"
#include "qemu/main-loop.h"
#include "qemu/sockets.h"
#include "qemu/rcu_queue.h"
#include "qemu/error-report.h"
#include "qapi/error.h"

struct AioHandler {
    QLIST_ENTRY(AioHandler) link;
    GPollFD poll;
    EventNotifier *notifier;
    SOCKET socket;
    HANDLE socket_event;
    IOHandler *read, *write;
    EventNotifierHandler *notify;
    void *opaque;
    unsigned ready;
    bool retired, probe;
};
static void lq_aio_dispose(AioHandler *handler)
{
    if (handler->socket_event) WSACloseEvent(handler->socket_event);
    g_free(handler);
}
static void lq_aio_reap(AioContext *context)
{
    if (qemu_lockcnt_count(&context->list_lock)) return;
    AioHandler *handler, *next;
    QLIST_FOREACH_SAFE(handler, &context->aio_handlers, link, next) {
        if (!qatomic_read(&handler->retired)) continue;
        QLIST_REMOVE_RCU(handler, link);
        lq_aio_dispose(handler);
    }
}
static void lq_aio_leave(AioContext *context)
{
    if (qemu_lockcnt_dec_and_lock(&context->list_lock)) {
        lq_aio_reap(context);
        qemu_lockcnt_unlock(&context->list_lock);
    }
}
static void lq_aio_retire(AioContext *context, AioHandler *handler)
{
    qatomic_set(&handler->retired, true);
    if (handler->socket_event) WSAEventSelect(handler->socket, NULL, 0);
    if (!g_source_is_destroyed(&context->source)) g_source_remove_poll(&context->source, &handler->poll);
}
static void lq_aio_install(AioContext *context, AioHandler *handler, HANDLE handle)
{
    handler->poll.fd = (gintptr)handle;
    handler->poll.events = G_IO_IN;
    QLIST_INSERT_HEAD_RCU(&context->aio_handlers, handler, link);
    g_source_add_poll(&context->source, &handler->poll);
}
void aio_set_fd_handler(AioContext *context, int fd, IOHandler *read, IOHandler *write,
                        AioPollFn *poll, IOHandler *poll_ready, void *opaque)
{
    if (!fd_is_socket(fd)) {
        error_report("MCU host AIO requires a socket descriptor: %d", fd);
        return;
    }
    SOCKET socket = _get_osfhandle(fd);
    qemu_lockcnt_lock(&context->list_lock);
    AioHandler *handler;
    QLIST_FOREACH(handler, &context->aio_handlers, link) {
        if (!handler->retired && handler->socket_event && handler->socket == socket) lq_aio_retire(context, handler);
    }
    if (read || write) {
        handler = g_new0(AioHandler, 1);
        handler->socket = socket;
        handler->socket_event = WSACreateEvent();
        if (handler->socket_event == WSA_INVALID_EVENT) abort();
        handler->read = read;
        handler->write = write;
        handler->opaque = opaque;
        handler->probe = true;
        long events = (read ? FD_READ | FD_ACCEPT | FD_CLOSE : 0) | (write ? FD_WRITE | FD_CONNECT | FD_CLOSE : 0);
        if (WSAEventSelect(socket, handler->socket_event, events)) abort();
        lq_aio_install(context, handler, handler->socket_event);
    }
    lq_aio_reap(context);
    qemu_lockcnt_unlock(&context->list_lock);
    aio_notify(context);
}
void aio_set_event_notifier(AioContext *context, EventNotifier *notifier,
                            EventNotifierHandler *notify, AioPollFn *poll, EventNotifierHandler *poll_ready)
{
    qemu_lockcnt_lock(&context->list_lock);
    AioHandler *handler;
    QLIST_FOREACH(handler, &context->aio_handlers, link) {
        if (!handler->retired && handler->notifier == notifier) lq_aio_retire(context, handler);
    }
    if (notify) {
        handler = g_new0(AioHandler, 1);
        handler->notifier = notifier;
        handler->notify = notify;
        lq_aio_install(context, handler, event_notifier_get_handle(notifier));
    }
    lq_aio_reap(context);
    qemu_lockcnt_unlock(&context->list_lock);
    aio_notify(context);
}
void aio_set_event_notifier_poll(AioContext *context, EventNotifier *notifier,
                                 EventNotifierHandler *begin, EventNotifierHandler *end)
{
    /* Busy-poll hooks are not supported by the Windows host adapter. */
}
static bool lq_aio_collect(AioContext *context)
{
    bool pending = false;
    AioHandler *handler;
    QLIST_FOREACH_RCU(handler, &context->aio_handlers, link) {
        if (qatomic_read(&handler->retired)) continue;
        if (!handler->socket_event) {
            /* GSource decides when its handle poll occurs. Probing a notifier
             * during prepare would consume it in the BH's own dispatch and
             * change deferred-cleanup ordering on the following iteration. */
            pending |= handler->poll.revents != 0;
            continue;
        }
        bool signaled = handler->poll.revents || WaitForSingleObject(handler->socket_event, 0) == WAIT_OBJECT_0;
        if (signaled) {
            WSANETWORKEVENTS events;
            if (WSAEnumNetworkEvents(handler->socket, handler->socket_event, &events)) memset(&events, 0, sizeof(events));
            handler->probe = true;
            handler->poll.revents = 0;
        }
        if (handler->probe) {
            fd_set reads, writes, errors;
            FD_ZERO(&reads); FD_ZERO(&writes); FD_ZERO(&errors);
            if (handler->read) FD_SET(handler->socket, &reads);
            if (handler->write) FD_SET(handler->socket, &writes);
            FD_SET(handler->socket, &errors);
            struct timeval immediate = {0};
            int count = select(0, &reads, &writes, &errors, &immediate);
            handler->ready = 0;
            if (count > 0) {
                if (FD_ISSET(handler->socket, &reads)) handler->ready |= G_IO_IN;
                if (FD_ISSET(handler->socket, &writes)) handler->ready |= G_IO_OUT;
                if (FD_ISSET(handler->socket, &errors)) handler->ready |= G_IO_ERR;
            }
            /* Preserve level readiness after partial reads/writes, but avoid
             * a select syscall on each idle loop with no new WinSock event. */
            handler->probe = handler->ready != 0;
        }
        pending |= handler->ready != 0;
    }
    return pending;
}
bool aio_prepare(AioContext *context)
{
    qemu_lockcnt_inc(&context->list_lock);
    bool pending = lq_aio_collect(context);
    lq_aio_leave(context);
    return pending;
}
bool aio_pending(AioContext *context) { return aio_prepare(context); }
static bool lq_aio_callbacks(AioContext *context)
{
    bool progress = false;
    lq_aio_collect(context);
    AioHandler *handler;
    QLIST_FOREACH_RCU(handler, &context->aio_handlers, link) {
        if (qatomic_read(&handler->retired)) continue;
        if (handler->notifier && handler->poll.revents) {
            handler->poll.revents = 0;
            handler->notify(handler->notifier);
            progress |= handler->notifier != &context->notifier;
        } else if (handler->socket_event) {
            unsigned ready = handler->ready;
            handler->ready = 0;
            if ((ready & (G_IO_IN | G_IO_ERR)) && handler->read) { handler->read(handler->opaque); progress = true; }
            if (!qatomic_read(&handler->retired) && (ready & (G_IO_OUT | G_IO_ERR)) && handler->write) {
                handler->write(handler->opaque); progress = true;
            }
        }
    }
    return progress;
}
void aio_dispatch(AioContext *context)
{
    qemu_lockcnt_inc(&context->list_lock);
    aio_bh_poll(context);
    lq_aio_callbacks(context);
    lq_aio_leave(context);
    timerlistgroup_run_timers(&context->tlg);
}
bool aio_poll(AioContext *context, bool blocking)
{
    assert(in_aio_context_home_thread(context == iohandler_get_aio_context() ? qemu_get_aio_context() : context));
    if (blocking) { qatomic_fetch_add(&context->notify_me, 2); smp_mb(); }
    qemu_lockcnt_inc(&context->list_lock);
    bool pending = lq_aio_collect(context);
    /* Keep the notifier in a coherent snapshot. Counting and copying across
     * concurrent insertions could otherwise omit the last wakeup handle. */
    qemu_lockcnt_lock(&context->list_lock);
    unsigned count = 0;
    AioHandler *handler;
    QLIST_FOREACH_RCU(handler, &context->aio_handlers, link) if (!qatomic_read(&handler->retired)) ++count;
    GPollFD local_polls[16];
    AioHandler *local_owners[16];
    g_autofree GPollFD *extra_polls = count > ARRAY_SIZE(local_polls) ? g_new(GPollFD, count) : NULL;
    g_autofree AioHandler **extra_owners = count > ARRAY_SIZE(local_owners) ? g_new(AioHandler *, count) : NULL;
    GPollFD *polls = extra_polls ? extra_polls : local_polls;
    AioHandler **owners = extra_owners ? extra_owners : local_owners;
    unsigned index = 0;
    QLIST_FOREACH_RCU(handler, &context->aio_handlers, link) {
        if (qatomic_read(&handler->retired)) continue;
        owners[index] = handler;
        polls[index++] = handler->poll;
    }
    qemu_lockcnt_unlock(&context->list_lock);
    int timeout = blocking && !pending ? qemu_timeout_ns_to_ms(aio_compute_timeout(context)) : 0;
    int result = g_poll(polls, index, timeout);
    if (result < 0) error_report("MCU host g_poll failed: %s", strerror(errno));
    if (blocking) { qatomic_fetch_sub(&context->notify_me, 2); aio_notify_accept(context); }
    for (unsigned i = 0; i < index; ++i)
        if (!qatomic_read(&owners[i]->retired)) owners[i]->poll.revents |= polls[i].revents;
    bool progress = aio_bh_poll(context);
    progress |= lq_aio_callbacks(context);
    lq_aio_leave(context);
    progress |= timerlistgroup_run_timers(&context->tlg);
    return progress;
}
void aio_context_setup(AioContext *context) { }
void aio_context_destroy(AioContext *context)
{
    /* async.c has already destroyed list_lock. Finalization has no visitors. */
    AioHandler *handler, *next;
    QLIST_FOREACH_SAFE(handler, &context->aio_handlers, link, next) {
        QLIST_REMOVE(handler, link);
        if (handler->socket_event) WSAEventSelect(handler->socket, NULL, 0);
        lq_aio_dispose(handler);
    }
}
void aio_context_use_g_source(AioContext *context) { }
void aio_context_set_poll_params(AioContext *context, int64_t maximum, int64_t grow, int64_t shrink, Error **error)
{
    if (maximum) error_setg(error, "Host busy polling is unavailable on Windows");
}
void aio_context_set_aio_params(AioContext *context, int64_t maximum_batch) { }
