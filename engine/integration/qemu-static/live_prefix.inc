/* Same-owner prefix certification across runtime callbacks. Object refcount
 * is lifetime metadata, not interrupt state; all other bytes remain checked.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_LIVE_SKIP_PREFIX_NVIC
#define LQ_LIVE_SKIP_PREFIX_NVIC 0
#endif
static bool live_prefix_nvic_equal(const NVICState *current,const NVICState *origin)
{
    if(LQ_LIVE_SKIP_PREFIX_NVIC)return true;
    NVICState copy=*current;
    _Static_assert(offsetof(NVICState,parent_obj)==0,"review NVIC object embedding");
    _Static_assert(offsetof(SysBusDevice,parent_obj)==0,"review SysBus object embedding");
    _Static_assert(offsetof(DeviceState,parent_obj)==0,"review device object embedding");
    ((Object*)&copy)->ref=((const Object*)origin)->ref;
    return !memcmp(&copy,origin,sizeof(copy));
}
static bool live_prefix_nvic_selftest(const NVICState *live)
{
    NVICState a=*live,b=*live;
    const size_t first=offsetof(Object,ref),last=first+sizeof(((Object*)0)->ref);
    if(!live_prefix_nvic_equal(&a,&b))return false;
    // Exhaustive byte mutations in copies: the ONLY tolerated bytes are the
    // lifetime counter. CPU, vectors, caches, wiring and all other metadata
    // retain the earlier complete-image refusal contract.
    for(size_t i=0;i<sizeof(a);++i){((uint8_t*)&a)[i]^=1;
        bool equal=live_prefix_nvic_equal(&a,&b);
        ((uint8_t*)&a)[i]^=1;
        if(equal!=(i>=first && i<last))return false;
    }
    fprintf(stderr,"livePrefixSelftest=nvicBytes:%zu,onlyObjectRefIgnored:%zu-%zu,live-untouched\n",sizeof(a),first,last);
    return true;
}
