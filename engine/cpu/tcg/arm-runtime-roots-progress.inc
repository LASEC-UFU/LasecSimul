/* Read-only private runtime diagnostic, composed after its implementation.
 * SPDX-License-Identifier: GPL-3.0-or-later */
int lq_tcg_arm_runtime_roots_progress(LqTcgArmRuntime *runtime,LqTcgRuntimeRoots *output)
{
    if(!runtime || !output)return -EINVAL;
    if(!bql_locked() || runtime->owner!=qemu_get_thread_id())return -EPERM;
    *output=runtime->roots;return 0;
}
