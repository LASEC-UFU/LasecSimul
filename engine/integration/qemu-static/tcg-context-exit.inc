/* Quiescent system-mode TCG context storage retirement, after code/RCU release.
 * The machine, CPUs and module remain alive. No restart of this module.
 * SPDX-License-Identifier: GPL-3.0-or-later */
bool lqemu_tcg_context_release_requested(void)
{
#if defined(_WIN32) && defined(LQEMU_LIBRARY) && !defined(CONFIG_USER_ONLY) && !defined(CONFIG_PLUGIN) && !defined(CONFIG_TCG_INTERPRETER)
    const char *names[] = { "LASECSIMUL_LQEMU_TCG_CONTEXT_RELEASE",
        "LASECSIMUL_LQEMU_CPU_TCG_RELEASE", "LASECSIMUL_LQEMU_RCU_STOP" };
    for (unsigned i = 0; i < ARRAY_SIZE(names); ++i) {
        const char *value = getenv(names[i]);
        if (!value || strcmp(value, "1")) return false;
    }
    return lqemu_tcg_release_requested();
#else
    return false;
#endif
}

/* Called on the owner, while its fiber unwinds, before any context is freed. */
void lqemu_tcg_detach_owner_context(void)
{
    if (lqemu_tcg_context_release_requested()) {
        tcg_ctx = NULL;
        fprintf(stderr, "[LQEMU] TCG owner context detached\n");
    }
}

typedef struct LqTcgStorage {
    GHashTable *contexts, *pools, *constants;
    size_t bytes;
} LqTcgStorage;

static LqTcgStorage lq_tcg_storage_new(void)
{
    return (LqTcgStorage) { .contexts = g_hash_table_new(g_direct_hash, g_direct_equal),
        .pools = g_hash_table_new(g_direct_hash, g_direct_equal),
        .constants = g_hash_table_new(g_direct_hash, g_direct_equal) };
}

static void lq_tcg_collect_storage(LqTcgStorage *storage, TCGContext *context)
{
    if (!context || !g_hash_table_add(storage->contexts, context)) return;
    if (context != &tcg_init_ctx) storage->bytes += sizeof(*context);
    TCGPool *heads[] = { context->pool_first, context->pool_first_large };
    for (unsigned i = 0; i < ARRAY_SIZE(heads); ++i) {
        for (TCGPool *p = heads[i]; p && g_hash_table_add(storage->pools, p); p = p->next) {
            storage->bytes += sizeof(*p) + p->size;
        }
    }
    for (unsigned i = 0; i < TCG_TYPE_COUNT; ++i) {
        if (context->const_table[i]) g_hash_table_add(storage->constants, context->const_table[i]);
    }
}

static void lq_tcg_dispose_storage(LqTcgStorage *storage)
{
    GHashTableIter iter;
    gpointer entry;
    /* Keys in constant maps can refer into context storage. Dispose them first. */
    g_hash_table_iter_init(&iter, storage->constants);
    while (g_hash_table_iter_next(&iter, &entry, NULL)) g_hash_table_destroy(entry);
    g_hash_table_destroy(storage->constants);
    g_hash_table_iter_init(&iter, storage->pools);
    while (g_hash_table_iter_next(&iter, &entry, NULL)) g_free(entry);
    g_hash_table_destroy(storage->pools);
    g_hash_table_iter_init(&iter, storage->contexts);
    while (g_hash_table_iter_next(&iter, &entry, NULL)) {
        if (entry != &tcg_init_ctx) g_free(entry);
    }
    g_hash_table_destroy(storage->contexts);
}

static void lq_tcg_storage_selftest(void)
{
    TCGContext *a = g_new0(TCGContext, 1), *b = g_new0(TCGContext, 1);
    TCGPool *small = g_malloc0(sizeof(*small) + 32), *large = g_malloc0(sizeof(*large) + 64);
    small->size = 32; large->size = 64;
    small->next = large; /* Shared suffix, also reachable through the large head. */
    a->pool_first = b->pool_first = small;
    a->pool_first_large = b->pool_first_large = large;
    a->const_table[0] = b->const_table[0] = g_hash_table_new(g_direct_hash, g_direct_equal);
    LqTcgStorage storage = lq_tcg_storage_new();
    lq_tcg_collect_storage(&storage, a);
    lq_tcg_collect_storage(&storage, b);
    lq_tcg_collect_storage(&storage, a);
    assert(g_hash_table_size(storage.contexts) == 2 && g_hash_table_size(storage.pools) == 2 &&
           g_hash_table_size(storage.constants) == 1);
    assert(storage.bytes == 2 * sizeof(*a) + 2 * sizeof(*small) + 96);
    lq_tcg_dispose_storage(&storage);
    fprintf(stderr, "[LQEMU] TCG context shared-storage selftest passed\n");
}

size_t lqemu_tcg_release_contexts(void)
{
    static bool released;
    if (!lqemu_tcg_context_release_requested() || released) return 0;
    /* The call site is after successful cache release and the final RCU join. */
    assert(!tcg_code_gen_epilogue && !tcg_init_ctx.code_gen_buffer);
    /* A cloned context can reset and free its inherited large-pool chain.
     * Do not traverse an initializer chain whose ownership is unproven. */
    if (tcg_init_ctx.pool_first_large) {
        fprintf(stderr, "[LQEMU] TCG context release refused: initializer large-pool ownership\n");
        return 0;
    }
    LqTcgStorage storage = lq_tcg_storage_new();
    unsigned count = qatomic_read(&tcg_cur_ctxs);
    for (unsigned i = 0; i < count; ++i) {
        TCGContext *context = qatomic_read(&tcg_ctxs[i]);
        assert(context && !context->code_gen_buffer);
        lq_tcg_collect_storage(&storage, context);
    }
    lq_tcg_collect_storage(&storage, &tcg_init_ctx);
    unsigned pools = g_hash_table_size(storage.pools), tables = g_hash_table_size(storage.constants);
    size_t bytes = storage.bytes + tcg_max_ctxs * sizeof(*tcg_ctxs);
    lq_tcg_dispose_storage(&storage);
    g_free(tcg_ctxs); tcg_ctxs = NULL;
    tcg_cur_ctxs = tcg_max_ctxs = 0;
    tcg_ctx = NULL; tcg_env = NULL;
    memset(&tcg_init_ctx, 0, sizeof(tcg_init_ctx));
    TCGArgConstraint *constraints = tcg_op_defs[0].args_ct;
    for (unsigned i = 0; i < NB_OPS; ++i) {
        bytes += (tcg_op_defs[i].nb_iargs + tcg_op_defs[i].nb_oargs) * sizeof(*constraints);
        tcg_op_defs[i].args_ct = NULL;
    }
    g_free(constraints);
    released = true;
    fprintf(stderr, "[LQEMU] TCG contexts released contexts=%u pools=%u tables=%u knownBytes=%zu\n",
            count, pools, tables, bytes);
    const char *probe = getenv("LASECSIMUL_LQEMU_TCG_CONTEXT_SELFTEST");
    if (probe && !strcmp(probe, "1")) {
        lq_tcg_storage_selftest();
        assert(lqemu_tcg_release_contexts() == 0);
        fprintf(stderr, "[LQEMU] TCG context repeated cleanup selftest passed\n");
    }
    return bytes;
}
