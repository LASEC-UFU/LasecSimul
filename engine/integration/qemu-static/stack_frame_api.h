/* Private frame experiment. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_STACK_FRAME_API_H
#define LQ_STACK_FRAME_API_H
#include <stdint.h>
typedef struct LqCpu LqCpu;
typedef struct LqStackFrameStats {
    uint64_t attempts,pushes,pops,permissionQueries,ramWords,fallbacks;
} LqStackFrameStats;
typedef struct LqStackFrameApi {
    uint32_t struct_size,version;
    int (*control)(LqCpu *,uint32_t,LqStackFrameStats *);
} LqStackFrameApi;
typedef const LqStackFrameApi *(*LqStackFrameLookup)(uint32_t);
#endif
