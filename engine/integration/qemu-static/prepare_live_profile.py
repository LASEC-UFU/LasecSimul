"""Diagnostic owner phases of the two-plane live executor, never throughput.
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
    a=p.parse_args();source=a.source.resolve();plan=json.loads((source/'plan.json').read_text())
    for file,digest in plan['files'].items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);folder=out/'source';shutil.copytree(source/'source',folder)
    stages=('bind','begin','run','sample','resolve')
    file=folder/'live_engine.inc';text=file.read_text()
    def replace(old,new):
        nonlocal text
        assert text.count(old)==1,old;text=text.replace(old,new)
    header='''typedef struct LiveProfile {uint64_t ns[5],calls[5];} LiveProfile;
static __thread LiveProfile live_profile;
static __thread uint64_t live_profile_accepted;
#define LIVE_PROFILE(index,code) do {int64_t start=g_get_monotonic_time();code;live_profile.ns[index]+=(uint64_t)(g_get_monotonic_time()-start)*1000;live_profile.calls[index]++;}while(0)
'''
    replace('typedef struct LiveCall {',header+'typedef struct LiveCall {')
    for index,old in enumerate((
        'status=lq_test_live_bind(in,c->bindings,c->count,c->revision);',
        'status=lq_test_live_begin(in,c->future,c->budget,c->accepted,c->revision,&c->result,&allowed);',
        'run_status=dispatch(in,&run);',
        'status=lq_test_live_sample(in,c->future,&c->result);',
        'status=lq_test_live_resolve(in,c->token,c->commit,c->accepted,c->revision,&c->result);')):
        replace(old,'LIVE_PROFILE('+str(index)+','+old+');')
    replace('    live_api_entry=false;return status;',
        '    if(c->operation==2 && !status && c->result.stage==LQ_LIVE_ACCEPTED && ++live_profile_accepted%1000==0){\n'+''.join(
            '        fprintf(stderr,"livePhase='+name+',calls:%llu,totalNs:%llu\\n",(unsigned long long)live_profile.calls['+str(i)+'],(unsigned long long)live_profile.ns['+str(i)+']);\n' for i,name in enumerate(stages))+'    }\n    live_api_entry=false;return status;')
    file.write_bytes(text.encode());files={str(file):sha(file) for file in folder.iterdir()};files[plan['linkDefinition']]=sha(plan['linkDefinition'])
    variants=copy.deepcopy(plan['variants']['fast'])
    for row in variants:row['source']=str(folder/Path(row['source']).name)
    save(out/'plan.json',dict(files=files,variants=dict(profile=variants),linkDefinition=plan['linkDefinition'],privateExtraExports=plan['privateExtraExports']))
    save(out/'report.json',dict(passed=True,inputs={str(file):sha(file) for file in (source/'plan.json',Path(__file__).resolve())},files=files,profileOnly=True,throughputEvidence=False))
    print(json.dumps(dict(passed=True,plan=str(out/'plan.json'))))


if __name__=='__main__':main()
