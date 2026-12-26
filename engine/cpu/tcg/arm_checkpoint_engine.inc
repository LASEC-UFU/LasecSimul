/* Appended to the exclusive engine; exported only by the opt-in definition.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_checkpoint_api.h"
static int checkpoint_query(LqCpu *cpu,LqCpuCheckpointState *out)
{
    if(!out)return -EINVAL;
    LqCpuCheckpointState next;Call c={.op=CHECKPOINT_QUERY,.buffer=&next};int status=invoke(cpu,&c);
    if(!status)*out=next;
    return status;
}
static int checkpoint_begin(LqCpu *cpu,const LqCpuCheckpointConfig *config,LqCpuCheckpointState *out)
{
    if(!config || !out)return -EINVAL;
    LqCpuCheckpointState next;Call c={.op=CHECKPOINT_BEGIN,.input=config,.buffer=&next};int status=invoke(cpu,&c);
    if(!status)*out=next;
    return status;
}
static int checkpoint_resolve(LqCpu *cpu,const LqCpuCheckpointResolution *resolution,LqCpuCheckpointState *out)
{
    if(!resolution || !out)return -EINVAL;
    LqCpuCheckpointState next;Call c={.op=CHECKPOINT_RESOLVE,.input=resolution,.buffer=&next};int status=invoke(cpu,&c);
    if(!status)*out=next;
    return status;
}
static int checkpoint_begin_prefix(LqCpu *cpu,const LqCpuCheckpointConfig *config,LqCpuCheckpointState *out)
{
    if(!config || !out)return -EINVAL;
    LqCpuCheckpointState next;Call c={.op=CHECKPOINT_BEGIN_PREFIX,.input=config,.buffer=&next};int status=invoke(cpu,&c);
    if(!status)*out=next;return status;
}
static int checkpoint_commit_prefix(LqCpu *cpu,const LqCpuCheckpointResolution *resolution,LqCpuCheckpointState *out)
{
    if(!resolution || !out)return -EINVAL;
    LqCpuCheckpointState next;Call c={.op=CHECKPOINT_COMMIT_PREFIX,.input=resolution,.buffer=&next};int status=invoke(cpu,&c);
    if(!status)*out=next;return status;
}
const LqCpuCheckpointApi *lq_cpu_checkpoint_api(const char *engine,uint32_t version)
{
    static const LqCpuCheckpointApi api={LQ_CPU_CHECKPOINT_API_VERSION,sizeof(LqCpuCheckpointApi),
        LQ_CPU_CHECKPOINT_EXPERIMENTAL,0,checkpoint_query,checkpoint_begin,checkpoint_resolve};
    static const LqCpuCheckpointPrefixApi prefix={{LQ_CPU_CHECKPOINT_PREFIX_API_VERSION,sizeof(LqCpuCheckpointPrefixApi),
        LQ_CPU_CHECKPOINT_EXPERIMENTAL,0,checkpoint_query,checkpoint_begin_prefix,checkpoint_resolve},checkpoint_commit_prefix};
    if(!engine || strcmp(engine,"tcg-arm"))return NULL;
    return version==LQ_CPU_CHECKPOINT_API_VERSION?&api:version==LQ_CPU_CHECKPOINT_PREFIX_API_VERSION?&prefix.base:NULL;
}
