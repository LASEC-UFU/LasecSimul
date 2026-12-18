/* Windows raw-file backend boundary for the MCU library profile.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_MCU_FILE_AIO_H
#define LQEMU_MCU_FILE_AIO_H
#ifndef _WIN32
#error This file backend boundary is Windows-only
#endif
#include "block/aio.h"
#include "qemu/iov.h"
#include <windows.h>

/* Operation identifiers consumed by the retained file/IOCP backends. */
enum {
    QEMU_AIO_READ = 1,
    QEMU_AIO_WRITE = 2,
    QEMU_AIO_FLUSH = 8,
    QEMU_AIO_TYPE_MASK = QEMU_AIO_READ | QEMU_AIO_WRITE | QEMU_AIO_FLUSH
};
typedef struct QEMUWin32AIOState QEMUWin32AIOState;
QEMUWin32AIOState *win32_aio_init(void);
void win32_aio_cleanup(QEMUWin32AIOState *state);
int win32_aio_attach(QEMUWin32AIOState *state, HANDLE file);
BlockAIOCB *win32_aio_submit(BlockDriverState *backend, QEMUWin32AIOState *state,
                            HANDLE file, uint64_t offset, uint64_t bytes,
                            QEMUIOVector *vector, BlockCompletionFunc *completion,
                            void *opaque, int operation);
void win32_aio_detach_aio_context(QEMUWin32AIOState *state, AioContext *context);
void win32_aio_attach_aio_context(QEMUWin32AIOState *state, AioContext *context);
#endif
