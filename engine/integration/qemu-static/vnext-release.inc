/* Retire the Windows DLL's mapped view and its own three kernel handles.
 * Core's handles/view are independent. Borrowed device timers are not freed.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#if defined(_WIN32) && defined(LQEMU_LIBRARY)
static bool lq_vnext_close_owned_handle(HANDLE *slot, unsigned *closed)
{
    if (!*slot) return true;
    if (!CloseHandle(*slot)) {
        fprintf(stderr, "[LQEMU] vNext transport CloseHandle failed error=%lu\n", (unsigned long)GetLastError());
        return false;
    }
    *slot = NULL;
    ++*closed;
    return true;
}

static bool lq_vnext_release_owned(unsigned *views, unsigned *handles)
{
    *views = *handles = 0;
    if (vnext_base) {
        if (!UnmapViewOfFile(vnext_base)) {
            fprintf(stderr, "[LQEMU] vNext transport UnmapViewOfFile failed error=%lu\n", (unsigned long)GetLastError());
            return false;
        }
        vnext_base = NULL;
        vnext_control = NULL;
        ++*views;
    }
    bool mapping = lq_vnext_close_owned_handle(&lq_vnext_mapping, handles);
    bool core = lq_vnext_close_owned_handle(&vnext_core_event, handles);
    bool artifact = lq_vnext_close_owned_handle(&vnext_artifact_event, handles);
    return mapping && core && artifact;
}
#endif

bool lqemu_vnext_release_transport(void)
{
#if defined(_WIN32) && defined(LQEMU_LIBRARY)
    const char *enabled = getenv("LASECSIMUL_LQEMU_TRANSPORT_RELEASE");
    if (!enabled || strcmp(enabled, "1") || !vnext_base) return false;
    if (!lqemu_inproc_io_cleanup_synchronized() || !lqemu_inproc_vcpu_exited()) {
        fprintf(stderr, "[LQEMU] vNext transport release refused: coordinated I/O/owner completion required\n");
        return false;
    }
    /* The DLL caller has already joined RCU and retired the MMIO bridge. */
    assert(!vnext_transport_ready && !vnext_heartbeat_timer && !vnext_lockstep_timer && !lq_vnext_vm_handler);
    vnext_lockstep = false;
    qatomic_set(&vnext_lockstep_holding, false);
    qatomic_set(&vnext_reply_holding, false);
    vnext_reply_done = NULL;
    vnext_reply_opaque = NULL;
    vnext_reply_resume = NULL;
    memset(vnext_hold_resume, 0, sizeof(vnext_hold_resume));
    vnext_hold_resume_count = 0;
    memset(vnext_cpus, 0, sizeof(vnext_cpus));
    memset(vnext_held_flush, 0, sizeof(vnext_held_flush));
    unsigned views, handles;
    if (!lq_vnext_release_owned(&views, &handles)) return false;
    fprintf(stderr, "[LQEMU] vNext transport released views=%u handles=%u active=0 references=0\n", views, handles);
    const char *test = getenv("LASECSIMUL_LQEMU_TRANSPORT_RELEASE_SELFTEST");
    if (test && !strcmp(test, "1")) {
        bool repeated = lq_vnext_release_owned(&views, &handles);
        assert(repeated && !views && !handles && !vnext_base && !vnext_control);
        fprintf(stderr, "[LQEMU] vNext transport repeated release views=0 handles=0\n");
    }
    return true;
#else
    return false;
#endif
}
