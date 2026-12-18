/* Host work execution boundary, independently implemented.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_THREAD_POOL_H
#define LQEMU_THREAD_POOL_H
#include "block/aio.h"
#define THREAD_POOL_MAX_THREADS_DEFAULT 64
typedef struct ThreadPool ThreadPool;
typedef int ThreadPoolFunc(void *argument);
ThreadPool *thread_pool_new(AioContext *context);
void thread_pool_free(ThreadPool *pool);
void thread_pool_update_params(ThreadPool *pool, AioContext *context);
/* Submission belongs to the current AioContext. Completions, including queued
 * cancellation, run on that context, never directly on a worker. */
BlockAIOCB *thread_pool_submit_aio(ThreadPoolFunc *, void *, BlockCompletionFunc *, void *);
int coroutine_fn thread_pool_submit_co(ThreadPoolFunc *, void *);
void thread_pool_submit(ThreadPoolFunc *, void *);
#endif
