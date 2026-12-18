/* Experimental code-cache release after quiescence and completed RCU join.
 * SPDX-License-Identifier: GPL-3.0-or-later */
bool lqemu_tcg_release_requested(void)
{
#if defined(_WIN32) && defined(LQEMU_LIBRARY) && !defined(USE_STATIC_CODE_GEN_BUFFER)
    const char *flag = getenv("LASECSIMUL_LQEMU_TCG_RELEASE");
    return flag && !strcmp(flag, "1");
#else
    return false;
#endif
}
static void lq_tcg_clear_context_code(TCGContext *context)
{
    context->gen_tb = NULL;
    context->code_buf = context->code_ptr = NULL;
    context->code_gen_buffer = context->code_gen_ptr = context->data_gen_ptr = context->code_gen_highwater = NULL;
    context->code_gen_buffer_size = 0;
}
size_t lqemu_tcg_release_code(void)
{
#if defined(_WIN32) && defined(LQEMU_LIBRARY) && !defined(USE_STATIC_CODE_GEN_BUFFER)
    if (!lqemu_tcg_release_requested() || !region.start_aligned || !lq_tcg_allocation_bytes) return 0;
    /* prepare_release reset the hash/jump caches and region trees before
     * RCU joined. All remaining trees are empty and own no generated TBs. */
    for (size_t i = 0; i < region.n; ++i) {
        struct tcg_region_tree *tree = region_trees + i * tree_size;
        assert(q_tree_nnodes(tree->tree) == 0);
    }
    lqemu_tcg_unregister_jit();
    size_t bytes = lq_tcg_allocation_bytes;
    if (!VirtualFree(region.start_aligned, 0, MEM_RELEASE)) {
        fprintf(stderr, "[LQEMU] TCG code release failed: %lu\n", (unsigned long)GetLastError());
        return 0;
    }
    for (size_t i = 0; i < region.n; ++i) {
        struct tcg_region_tree *tree = region_trees + i * tree_size;
        q_tree_destroy(tree->tree);
        qemu_mutex_destroy(&tree->lock);
    }
    qemu_vfree(region_trees); region_trees = NULL;
    for (unsigned i = 0; i < qatomic_read(&tcg_cur_ctxs); ++i) lq_tcg_clear_context_code(qatomic_read(&tcg_ctxs[i]));
    lq_tcg_clear_context_code(&tcg_init_ctx);
#ifndef CONFIG_TCG_INTERPRETER
    tcg_qemu_tb_exec = NULL;
#endif
    tcg_code_gen_epilogue = NULL;
    qemu_mutex_destroy(&region.lock);
    memset(&region, 0, sizeof(region)); lq_tcg_allocation_bytes = 0;
    fprintf(stderr, "[LQEMU] TCG executable cache released bytes=%zu; JIT unregistered\n", bytes);
    return bytes;
#else
    return 0;
#endif
}
