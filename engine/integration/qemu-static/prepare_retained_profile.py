"""Instrument owner phases in a separate retained-result diagnostic DLL.
Never use the resulting factor as throughput evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import shutil
from test_service_api import sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('source','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();source=a.source.resolve();plan=json.loads((source/'plan.json').read_text());receipt=json.loads((source/'report.json').read_text())
    assert receipt['passed']
    for file,digest in plan['files'].items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);folder=out/'source';shutil.copytree(source/'source',folder)
    file=folder/'retained_block_instance.inc';text=file.read_text()
    def replace(old,new):
        nonlocal text
        assert text.count(old)==1,old;text=text.replace(old,new)
    stages=('frame','memory','abort','origin','current','check','apply')
    declarations='typedef struct RetainedProfile {\n'+''.join('uint64_t '+name+'_ns,'+name+'_calls;\n' for name in stages)+'} RetainedProfile;\nstatic __thread RetainedProfile retained_profile;\n'
    declarations+='''#define RETAIN_PROFILE(field,code) do {int64_t profile_start=g_get_monotonic_time();code;retained_profile.field##_ns+=(uint64_t)(g_get_monotonic_time()-profile_start)*1000;retained_profile.field##_calls++;}while(0)
'''
    replace('typedef struct RetainedBlock {',declarations+'typedef struct RetainedBlock {')
    replace('    g_assert(!lq_test_retained_pending(in));','    g_assert(!lq_test_retained_pending(in));\n'+''.join(
        '    fprintf(stderr,"retainedPhase='+name+',calls:%llu,totalNs:%llu\\n",(unsigned long long)retained_profile.'+name+'_calls,(unsigned long long)retained_profile.'+name+'_ns);\n' for name in stages)+'    memset(&retained_profile,0,sizeof(retained_profile));')
    for stage,old in (
        ('frame','status=compact_frame_capture(in,system,&s->future);'),
        ('memory','status=lq_retained_memory_capture(checkpoint->memory,&s->memory);'),
        ('abort','status=lq_tcg_arm_checkpoint_resolve(in,token,false);'),
        ('origin','lq_retained_memory_origin(s->memory);'),
        ('current','status=compact_frame_capture(in,system,&current);'),
        ('check','status=lq_retained_memory_check(s->memory);'),
        ('apply','lq_retained_memory_apply(s->memory);')):
        replace(old,'RETAIN_PROFILE('+stage+','+old+');')
    file.write_bytes(text.encode())
    variants=copy.deepcopy(plan['variants']['fast'])
    for row in variants:row['source']=str(folder/Path(row['source']).name)
    files={str(file):sha(file) for file in folder.iterdir()}
    files[plan['linkDefinition']]=sha(plan['linkDefinition'])
    save(out/'plan.json',dict(files=files,variants=dict(profile=variants),linkDefinition=plan['linkDefinition'],privateExtraExports=plan['privateExtraExports']))
    save(out/'report.json',dict(passed=True,inputs={str(file):sha(file) for file in (source/'plan.json',source/'report.json',Path(__file__).resolve())},files=files,profileOnly=True,throughputEvidence=False))
    print(json.dumps(dict(passed=True,plan=str(out/'plan.json'))))


if __name__=='__main__':main()
