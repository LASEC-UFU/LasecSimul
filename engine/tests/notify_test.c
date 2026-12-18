/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/notify.h"
#include <stdio.h>
#include <stdlib.h>

static int failures, order[32], count;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); ++failures; } } while (0)
typedef struct Listener { Notifier n; int id; bool remove; } Listener;
static void call(Notifier *n, void *data) {
    Listener *item = (Listener *)n;
    CHECK(data == &count);
    order[count++] = item->id;
    if (item->remove) notifier_remove(n);
}
static void free_self(Notifier *n, void *data) {
    CHECK(data == &count);
    ++count;
    notifier_remove(n);
    free(n);
}
typedef struct ResultListener { NotifierWithReturn n; int id, result; bool remove; } ResultListener;
static int returning(NotifierWithReturn *n, void *data, Error **errp) {
    ResultListener *item = (ResultListener *)n;
    CHECK(data == &count && errp == NULL);
    order[count++] = item->id;
    if (item->remove) notifier_with_return_remove(n);
    return item->result;
}
int main(void) {
    NotifierList list = NOTIFIER_LIST_INITIALIZER(list);
    Listener a = {{.notify = call}, 1, false}, b = {{.notify = call}, 2, true}, c = {{.notify = call}, 3, false};
    CHECK(notifier_list_empty(&list));
    notifier_list_notify(&list, &count);
    notifier_list_add(&list, &a.n); notifier_list_add(&list, &b.n); notifier_list_add(&list, &c.n);
    notifier_list_notify(&list, &count);
    CHECK(count == 3 && order[0] == 3 && order[1] == 2 && order[2] == 1);
    notifier_remove(&a.n); notifier_remove(&c.n);
    CHECK(notifier_list_empty(&list));
    notifier_list_add(&list, &b.n); // removed listener can be registered again
    Notifier *dynamic = malloc(sizeof(*dynamic));
    CHECK(dynamic != NULL);
    if (dynamic) { dynamic->notify = free_self; notifier_list_add(&list, dynamic); }
    count = 0;
    notifier_list_notify(&list, &count);
    CHECK(count == (dynamic ? 2 : 1) && notifier_list_empty(&list));
    notifier_list_init(&list);
    NotifierWithReturnList results = NOTIFIER_WITH_RETURN_LIST_INITIALIZER(results);
    ResultListener x = {{.notify = returning}, 1, 0, true}, y = {{.notify = returning}, 2, -7, true}, z = {{.notify = returning}, 3, 0, false};
    CHECK(notifier_with_return_list_notify(&results, &count, NULL) == 0);
    notifier_with_return_list_add(&results, &x.n); notifier_with_return_list_add(&results, &y.n); notifier_with_return_list_add(&results, &z.n);
    count = 0;
    CHECK(notifier_with_return_list_notify(&results, &count, NULL) == -7);
    CHECK(count == 2 && order[0] == 3 && order[1] == 2);
    notifier_with_return_remove(&z.n);
    CHECK(notifier_with_return_list_notify(&results, &count, NULL) == 0 && count == 3 && order[2] == 1);
    CHECK(results.notifiers.lh_first == NULL);
    notifier_with_return_list_init(&results);
    printf("notify: %d failures\n", failures);
    return failures != 0;
}
