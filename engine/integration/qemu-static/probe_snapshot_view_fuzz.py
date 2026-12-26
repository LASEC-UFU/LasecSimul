"""Add malformed-buffer differential checks to the private shared-view oracle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import subprocess
import sys
from native_packet_sdk import sha,save
from profile_native_irq import replace

FUZZ=r'''
static bool snapshot_view_same(LqTcgArmRunner *runner,const void *buf,size_t size)
{
    LqTcgArmSnapshotState *a=g_malloc(sizeof(*a)),*b=g_malloc(sizeof(*b));
    memset(a,0xa5,sizeof(*a));memset(b,0xa5,sizeof(*b));
    int aa=snapshot_view_reference(runner,buf,size,a),bb=snapshot_view_candidate(runner,buf,size,b);
    bool equal=aa==bb && !memcmp(a,b,sizeof(*a));
    if(equal && aa){const uint8_t *bytes=(const uint8_t*)a;for(size_t i=0;i<sizeof(*a);++i)if(bytes[i]!=0xa5){equal=false;break;}}
    if(!equal)fprintf(stderr,"snapshot view fuzz mismatch status=%d/%d bytes=%zu\n",aa,bb,size);
    g_free(a);g_free(b);return equal;
}
static int snapshot_view_fuzz(LqTcgArmRunner *runner,const void *buf,size_t size)
{
    if(!buf || size<LQ_TCG_ARM_SNAPSHOT_HEADER)return -EPROTO;
    uint8_t *copy=g_malloc(size+sizeof(LqTcgArmSnapshotState)+8);unsigned cases=0;bool equal=true;
    uint32_t seed=0x48170a1u;
    for(unsigned i=0;i<128 && equal;++i){
        memcpy(copy,buf,size);seed=seed*1664525u+1013904223u;
        size_t at=i<32?((size_t)i*8)%size:seed%size;
        copy[at]^=(uint8_t)(1u<<(i%8));equal=snapshot_view_same(runner,copy,size);++cases;
    }
    const size_t lengths[]={0,1,LQ_TCG_ARM_SNAPSHOT_HEADER-1,size/2,size-1};
    for(unsigned i=0;i<G_N_ELEMENTS(lengths) && equal;++i){equal=snapshot_view_same(runner,buf,lengths[i]);++cases;}
    if(equal){equal=snapshot_view_same(runner,NULL,0);++cases;}
    if(equal){equal=snapshot_view_same(runner,buf,SIZE_MAX);++cases;}
    for(unsigned offset=0;offset<2 && equal;++offset){
        memset(copy,0xa5,size+sizeof(LqTcgArmSnapshotState)+8);memcpy(copy,buf,size);
        void *before=g_memdup2(copy,size+sizeof(LqTcgArmSnapshotState)+8);
        LqTcgArmSnapshotState *alias=(LqTcgArmSnapshotState*)(copy+offset);
        int a=snapshot_view_reference(runner,copy,size,alias),b=snapshot_view_candidate(runner,copy,size,alias);
        equal=a==-EINVAL && b==a && !memcmp(copy,before,size+sizeof(LqTcgArmSnapshotState)+8);g_free(before);++cases;
    }
    if(equal){equal=snapshot_view_reference(runner,buf,size,NULL)==-EINVAL && snapshot_view_candidate(runner,buf,size,NULL)==-EINVAL;++cases;}
    g_free(copy);
    if(!equal){fprintf(stderr,"snapshot view fuzz mismatch case=%u\n",cases);return -EPROTO;}
    fprintf(stderr,"snapshotViewFuzzCases=%u\n",cases);return 0;
}
'''


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('native','preparation','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();previous=json.loads((args.preparation/'plan.json').read_text())
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);items=previous['variants']['diagnostic']
    original=next(item for item in items if Path(item['source']).name=='arm_snapshot_state.c')
    body=Path(original['source']).read_text(encoding='utf-8')
    body=replace(body,'int lq_tcg_arm_snapshot_state(',FUZZ+'\nint lq_tcg_arm_snapshot_state(')
    body=replace(body,'if(!b && !announced){announced=true;fprintf(stderr,"snapshotViewCompared=1\\n");}',
        'if(!b && !announced){if(snapshot_view_fuzz(runner,buf,size))return -EPROTO;announced=true;fprintf(stderr,"snapshotViewCompared=1\\n");}')
    source=out/'arm_snapshot_state.c';source.write_bytes(body.encode())
    files=dict(previous['files']);files[str(source)]=sha(source)
    items=[dict(item,source=str(source)) if item==original else item for item in items]
    plan=out/'plan.json';save(plan,dict(files=files,variants=dict(diagnostic=items)))
    save(out/'preparation.json',dict(passed=True,inputs={str(Path(__file__).resolve()):sha(__file__),
        str((args.preparation/'plan.json').resolve()):sha(args.preparation/'plan.json')},generated={str(source):sha(source)},planSha256=sha(plan)))
    subprocess.run([sys.executable,'-B',str(Path(__file__).with_name('build_private_native.py')),
        '--native',str(args.native.resolve()),'--plan',str(plan),'--output',str(out/'native')],check=True)


if __name__=='__main__':main()
