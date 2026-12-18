/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/init_registry.h"
#include <stdio.h>
static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); ++failures; } } while (0)
static LqInitRegistry registry;
static unsigned order[16], count;
static void a(void) { order[count++] = 1; }
static void b(void) { order[count++] = 2; }
static void c(void) { order[count++] = 3; }
static void add_during_run(void) {
    order[count++] = 4;
    CHECK(lq_init_add(&registry, c, 2) == LQ_INIT_OK);
    CHECK(lq_init_run(&registry, 2) == LQ_INIT_REENTRANT);
}
int main(void) {
    LqInitEntry storage[8];
    CHECK(lq_init_registry(&registry, storage, 8));
    CHECK(lq_init_add(&registry, a, 2) == LQ_INIT_OK);
    CHECK(lq_init_add(&registry, b, 1) == LQ_INIT_OK);
    CHECK(lq_init_add(&registry, add_during_run, 2) == LQ_INIT_OK);
    CHECK(lq_init_run(&registry, 2) == LQ_INIT_OK);
    CHECK(count == 3 && order[0] == 1 && order[1] == 4 && order[2] == 3);
    CHECK(lq_init_run(&registry, 2) == LQ_INIT_OK && count == 3);
    CHECK(lq_init_run(&registry, 1) == LQ_INIT_OK && count == 4 && order[3] == 2);
    CHECK(lq_init_add(&registry, NULL, 1) == LQ_INIT_ARGUMENT);
    CHECK(lq_init_run(&registry, 8) == LQ_INIT_ARGUMENT);
    CHECK(lq_init_add(&registry, a, 8) == LQ_INIT_ARGUMENT);
    while (registry.count < registry.capacity) CHECK(lq_init_add(&registry, a, 0) == LQ_INIT_OK);
    CHECK(lq_init_add(&registry, a, 0) == LQ_INIT_FULL);
    LqInitRegistry other;
    LqInitEntry other_storage[1];
    CHECK(lq_init_registry(&other, other_storage, 1));
    CHECK(lq_init_add(&other, b, 1) == LQ_INIT_OK);
    CHECK(lq_init_run(&other, 1) == LQ_INIT_OK && count == 5 && order[4] == 2);
    CHECK(registry.count == 8);
    printf("initialization registry: %d failures\n", failures);
    return failures ? 1 : 0;
}
