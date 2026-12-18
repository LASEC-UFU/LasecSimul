/* Independently implemented static MCU notification lists.
 * Public QEMU compatibility names are retained for the existing callers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/notify.h"

/* The pointer to the incoming link makes removal constant-time, including
 * the head. Both listener families have typed links, without aliasing casts. */
#define LQ_NOTIFY_LINKS(prefix, List, Item) \
void prefix##_list_init(List *list) { list->notifiers.lh_first = NULL; } \
void prefix##_list_add(List *list, Item *item) { \
    Item **head = &list->notifiers.lh_first; \
    item->node.le_prev = head; \
    item->node.le_next = *head; \
    if (*head) (*head)->node.le_prev = &item->node.le_next; \
    *head = item; \
} \
void prefix##_remove(Item *item) { \
    Item *after = item->node.le_next; \
    *item->node.le_prev = after; \
    if (after) after->node.le_prev = item->node.le_prev; \
    item->node.le_next = NULL; \
    item->node.le_prev = NULL; \
}
LQ_NOTIFY_LINKS(notifier, NotifierList, Notifier)
LQ_NOTIFY_LINKS(notifier_with_return, NotifierWithReturnList, NotifierWithReturn)
#undef LQ_NOTIFY_LINKS

bool notifier_list_empty(NotifierList *list) {
    return list->notifiers.lh_first == NULL;
}
void notifier_list_notify(NotifierList *list, void *data) {
    Notifier *item = list->notifiers.lh_first;
    while (item) {
        Notifier *after = item->node.le_next;
        item->notify(item, data);
        item = after;
    }
}
int notifier_with_return_list_notify(NotifierWithReturnList *list, void *data, Error **errp) {
    NotifierWithReturn *item = list->notifiers.lh_first;
    while (item) {
        NotifierWithReturn *after = item->node.le_next;
        int result = item->notify(item, data, errp);
        if (result) return result;
        item = after;
    }
    return 0;
}
