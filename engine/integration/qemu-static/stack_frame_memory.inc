/* Included by M-profile helpers; no architectural fault logic is replaced.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "exec/cpu-all.h"
#include "stack_frame_api.h"
#include "arm_checkpoint_barrier.h"
bool lq_tcg_arm_checkpoint_frame_excluded(CPUState *);
bool lq_test_stack_frame_allowed(CPUState *);
int lq_test_stack_frame_config(uint32_t,LqStackFrameStats *);
static __thread unsigned stack_frame_mode;
static __thread LqStackFrameStats stack_frame_stats;
int lq_test_stack_frame_config(uint32_t mode,LqStackFrameStats *out)
{
    if(!out || (mode>15 && mode!=UINT32_MAX))return -EINVAL;
    if(mode!=UINT32_MAX){stack_frame_mode=mode;stack_frame_stats=(LqStackFrameStats){0};}
    *out=stack_frame_stats;return 0;
}
static bool stack_frame_transfer(ARMCPU *cpu,uint32_t addr,ARMMMUIdx mmu_idx,
                                  bool basic,bool write,uint32_t words[8])
{
    ++stack_frame_stats.attempts;
    CPUARMState *env=&cpu->env;CPUState *cs=CPU(cpu);unsigned mode=stack_frame_mode;
    if(!mode || !basic || (addr&3) || addr>UINT32_MAX-31 ||
       ((addr^(addr+31))&TARGET_PAGE_MASK) ||
       !arm_feature(env,ARM_FEATURE_M) || !arm_feature(env,ARM_FEATURE_V7) ||
       arm_feature(env,ARM_FEATURE_V8) || arm_feature(env,ARM_FEATURE_M_SECURITY) ||
       !lq_test_stack_frame_allowed(cs))goto fallback;
#if !LQ_STACK_SKIP_MPU
    if(env->v7m.mpu_ctrl[M_REG_NS]&R_V7M_MPU_CTRL_ENABLE_MASK)goto fallback;
#endif
    GetPhysAddrResult first={0};ARMMMUFaultInfo fault={0};
    MMUAccessType access=write?MMU_DATA_STORE:MMU_DATA_LOAD;
    ++stack_frame_stats.permissionQueries;
    if(get_phys_addr(env,addr,access,0,mmu_idx,&first,&fault) ||
       first.f.phys_addr>UINT64_MAX-31)goto fallback;
    MemoryRegionCache cache={0};
    int64_t length=address_space_cache_init(&cache,arm_addressspace(cs,first.f.attrs),first.f.phys_addr,32,write);
    if(length<32 || !cache.ptr || !memory_region_is_ram(cache.mrs.mr)){
        address_space_cache_destroy(&cache);goto fallback;
    }
    /* Without permission reuse, perform all eight lookups before mutating.
     * A refusal falls back to the original ordered accesses/fault handling. */
    if(!(mode&1))for(unsigned i=1;i<8;++i){
        GetPhysAddrResult next={0};ARMMMUFaultInfo fi={0};++stack_frame_stats.permissionQueries;
        if(get_phys_addr(env,addr+4*i,access,0,mmu_idx,&next,&fi) ||
           next.f.phys_addr!=first.f.phys_addr+4*i ||
           memcmp(&next.f.attrs,&first.f.attrs,sizeof(first.f.attrs))){
            address_space_cache_destroy(&cache);goto fallback;
        }
    }
    const bool checkpointExcluded=(mode&8) && lq_tcg_arm_checkpoint_frame_excluded(cs);
    for(unsigned i=0;i<8;++i){
        MemTxResult tx=MEMTX_OK;uint64_t physical=first.f.phys_addr+4*i;
        if(!checkpointExcluded)lq_tcg_arm_checkpoint_before_helper_memory(cs,physical,4);
        if(write){
            if(mode&2){
                if(mode&4)stl_le_p(cache.ptr+4*i,words[i]);
                else address_space_stl_le_cached(&cache,4*i,words[i],first.f.attrs,&tx);
#if !LQ_STACK_SKIP_DIRTY
                /* Keep each write's original code-invalidation/dirty order. */
                if(!(mode&4))address_space_cache_invalidate(&cache,4*i,4);
#endif
            }else address_space_stl_le(arm_addressspace(cs,first.f.attrs),physical,words[i],first.f.attrs,&tx);
        }else{
            words[i]=(mode&4)?ldl_le_p(cache.ptr+4*i):(mode&2)?address_space_ldl_cached(&cache,4*i,first.f.attrs,&tx):
                address_space_ldl(arm_addressspace(cs,first.f.attrs),physical,first.f.attrs,&tx);
        }
        g_assert(tx==MEMTX_OK);++stack_frame_stats.ramWords;
    }
    if(write && (mode&4))address_space_cache_invalidate(&cache,0,32);
    address_space_cache_destroy(&cache);
    if(write)++stack_frame_stats.pushes;else ++stack_frame_stats.pops;
    return true;
fallback:
    ++stack_frame_stats.fallbacks;return false;
}
static bool stack_frame_push(ARMCPU *cpu,uint32_t addr,ARMMMUIdx mmu_idx,uint32_t xpsr,bool basic)
{
    CPUARMState *env=&cpu->env;
    uint32_t words[8]={env->regs[0],env->regs[1],env->regs[2],env->regs[3],env->regs[12],env->regs[14],env->regs[15],xpsr};
    return stack_frame_transfer(cpu,addr,mmu_idx,basic,true,words);
}
static bool stack_frame_pop(ARMCPU *cpu,uint32_t addr,ARMMMUIdx mmu_idx,uint32_t *xpsr,bool basic)
{
    uint32_t words[8];if(!stack_frame_transfer(cpu,addr,mmu_idx,basic,false,words))return false;
    CPUARMState *env=&cpu->env;
    for(unsigned i=0;i<4;++i)env->regs[i]=words[i];
    env->regs[12]=words[4];env->regs[14]=words[5];env->regs[15]=words[6];*xpsr=words[7];return true;
}
