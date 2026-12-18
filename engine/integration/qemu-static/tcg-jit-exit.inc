/* Remove debugger metadata before releasing executable storage.
 * SPDX-License-Identifier: GPL-3.0-or-later */
void lqemu_tcg_unregister_jit(void)
{
#ifdef ELF_HOST_MACHINE
    struct jit_code_entry *entry;
    while ((entry = __jit_debug_descriptor.first_entry) != NULL) {
        __jit_debug_descriptor.first_entry = entry->next_entry;
        if (entry->next_entry) entry->next_entry->prev_entry = NULL;
        __jit_debug_descriptor.relevant_entry = entry;
        __jit_debug_descriptor.action_flag = JIT_UNREGISTER_FN;
        __jit_debug_register_code();
        g_free((void *)entry->symfile_addr);
        entry->symfile_addr = NULL;
        entry->symfile_size = 0;
        entry->next_entry = entry->prev_entry = NULL;
    }
    __jit_debug_descriptor.relevant_entry = NULL;
    __jit_debug_descriptor.action_flag = JIT_NOACTION;
#endif
}
