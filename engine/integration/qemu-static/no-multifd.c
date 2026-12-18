/* Parallel migration is excluded: no channels, threads, queues or codecs.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "migration/multifd.h"

bool multifd_send_setup(void) { return false; }
int multifd_recv_setup(Error **errp)
{
    error_setg(errp, "Multifd is unavailable in the LQEMU MCU library profile");
    return -1;
}
void multifd_recv_new_channel(QIOChannel *ioc, Error **errp)
{
    error_setg(errp, "Multifd is unavailable in the LQEMU MCU library profile");
}
/* No state exists to stop or free. These are also called on paths where a
 * migration never started, including normal instance shutdown. */
void multifd_send_shutdown(void) { }
void multifd_recv_shutdown(void) { }
void multifd_recv_cleanup(void) { }
void multifd_ram_save_cleanup(void) { }
bool multifd_recv_all_channels_created(void) { return false; }
bool multifd_recv(void) { return false; }
int multifd_send_sync_main(void) { return -1; }
int multifd_ram_flush_and_sync(void) { return -1; }
bool multifd_queue_page(RAMBlock *block, ram_addr_t offset) { return false; }
bool multifd_send(MultiFDSendData **data) { return false; }
MultiFDRecvData *multifd_get_recv_data(void) { return NULL; }
MultiFDSendData *multifd_send_data_alloc(void) { return NULL; }
/* Void worker-only boundaries must never masquerade as successful work.
 * Reaching one after capability/start rejection is a lifecycle error. */
void multifd_send_channel_created(void) { abort(); }
void multifd_recv_sync_main(void) { abort(); }
void multifd_register_ops(int method, const MultiFDMethods *ops) { abort(); }
void multifd_send_fill_packet(MultiFDSendParams *p) { abort(); }
bool multifd_send_prepare_common(MultiFDSendParams *p) { return false; }
void multifd_send_zero_page_detect(MultiFDSendParams *p) { abort(); }
void multifd_recv_zero_page_process(MultiFDRecvParams *p) { abort(); }
void multifd_channel_connect(MultiFDSendParams *p, QIOChannel *ioc) { abort(); }
void multifd_ram_save_setup(void) { abort(); }
size_t multifd_ram_payload_size(void) { return 0; }
void multifd_ram_fill_packet(MultiFDSendParams *p) { abort(); }
int multifd_ram_unfill_packet(MultiFDRecvParams *p, Error **errp)
{
    error_setg(errp, "Multifd is unavailable in the LQEMU MCU library profile");
    return -1;
}
