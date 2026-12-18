/* Static MCU notification interface, independently implemented.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_COMPAT_NOTIFY_H
#define LQEMU_COMPAT_NOTIFY_H
#include <stdbool.h>
#include <stddef.h>

typedef struct Error Error;
typedef struct Notifier Notifier;
typedef struct NotifierWithReturn NotifierWithReturn;
typedef int (*NotifierWithReturnFunc)(NotifierWithReturn *, void *, Error **);

/* Intrusive links: registration initializes them, so callers need only set
 * notify before adding a stack-allocated listener. No allocation or locks.
 * The queue field names also support existing QLIST_EMPTY call sites. */
struct Notifier {
    void (*notify)(Notifier *, void *);
    struct { Notifier *le_next; Notifier **le_prev; } node;
};
typedef struct NotifierList {
    struct { Notifier *lh_first; } notifiers;
} NotifierList;
struct NotifierWithReturn {
    NotifierWithReturnFunc notify;
    struct { NotifierWithReturn *le_next; NotifierWithReturn **le_prev; } node;
};
typedef struct NotifierWithReturnList {
    struct { NotifierWithReturn *lh_first; } notifiers;
} NotifierWithReturnList;
#define NOTIFIER_LIST_INITIALIZER(head) {{NULL}}
#define NOTIFIER_WITH_RETURN_LIST_INITIALIZER(head) {{NULL}}

/* Dispatch is last-added first. A callback may remove itself. Other list
 * mutation requires the caller's serialization and listener lifetime rules;
 * in particular, a callback must not destroy a future listener in this pass. */
void notifier_list_init(NotifierList *);
void notifier_list_add(NotifierList *, Notifier *);
void notifier_remove(Notifier *);
void notifier_list_notify(NotifierList *, void *);
bool notifier_list_empty(NotifierList *);
void notifier_with_return_list_init(NotifierWithReturnList *);
void notifier_with_return_list_add(NotifierWithReturnList *, NotifierWithReturn *);
void notifier_with_return_remove(NotifierWithReturn *);
int notifier_with_return_list_notify(NotifierWithReturnList *, void *, Error **);
#endif
