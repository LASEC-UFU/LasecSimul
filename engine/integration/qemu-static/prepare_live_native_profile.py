"""Instrument exact current native layers, preserving graph/exports/resources.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import re
from prepare_compact_frame import compiled_source,replace
from test_service_api import sha,save
from test_context_retirement import verify


def instrument(body,name,index):
    pattern=r'((?:static\s+)?(?:int|bool|void|uint64_t)\s+'+name+r'\([^{};]*\)\s*\{)'
    body,count=re.subn(pattern,lambda m:m[0]+'\n    LQ_LIVE_PROFILE('+str(index)+');',body)
    assert count==1,(name,count);return body


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());outer=read(a.native);assert outer['passed']
    native=copy.deepcopy(read(a.native.parent/'fast/report.json'));verify(native);base=read(native['nativeReport']);verify(base)
    native['commands']=copy.deepcopy(base['commands']);native['sourceUnits']=base['sourceUnits'];native['sdkRoot']=base['sdkRoot']
    changed=0
    for row in outer['commands']:
        if not row['name'].startswith('fast-') or not row['name'].endswith('-compile'):continue
        index=row['name'].split('-')[1];scan=next(x for x in outer['commands'] if x['name']==f'fast-{index}-dependencies');source=compiled_source(row)
        old=next(x for x in native['commands'] if '-c' in x['command'] and compiled_source(x).name==source.name)
        old.update(command=row['command'],dependencies=scan['command'],output=row['command'][row['command'].index('-o')+1],cwd=row['cwd']);changed+=1
    assert changed==3;native['linkCommand']=next(x['command'] for x in outer['commands'] if x['name']=='fast-link');verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);save(out/'parent-native.json',native)
    own=Path(__file__).parent;trusted={Path(f).resolve():h for group in ('sourceHashes','dependencyHashes','externalHashes') for f,h in native[group].items()}
    originals={compiled_source(x).name:compiled_source(x) for x in native['commands'] if '-c' in x['command'] and compiled_source(x).name in ('arm_engine.c','arm_instance.c','arm_map.c','arm_run.c','arm_slice.c')}
    assert len(originals)==5;variants={};generated={}
    for name,stride in (('fast',67),('stride-sixty-one',61)):
        folder=out/name;folder.mkdir()
        for parent in (originals['arm_instance.c'].parent,originals['arm_engine.c'].parent):
            for file in parent.iterdir():
                if file.suffix in ('.h','.inc') and file.resolve() in trusted and not (folder/file.name).exists():
                    assert sha(file)==trusted[file.resolve()];(folder/file.name).write_bytes(file.read_bytes())
        (folder/'live_native_profile.h').write_bytes((f'#define LQ_LIVE_PROFILE_STRIDE {stride}\n'+(own/'live_native_profile.h').read_text()).encode())
        helpers={
            'arm_checkpoint.inc':[('checkpoint_begin_common',4),('checkpoint_context',7),('checkpoint_prefix_safe',23)],
            'compact_frame_capture.inc':[('compact_frame_capture',5),('compact_frame_check',6)],
            'arm_checkpoint_memory.inc':[('lq_tcg_arm_checkpoint_memory_check',9)],
            'live_memory.inc':[('lq_tcg_arm_checkpoint_memory_capture',8),('lq_live_memory_publish',13),('lq_live_memory_ready',22)],
            'live_instance.inc':[('lq_test_live_begin',3),('live_receipt',10),('lq_test_live_sample',11),('lq_test_live_resolve',12)],
            'arm_checkpoint_api.inc':[('checkpoint_state',20)],
            'live_engine.inc':[('live_execute','future?0:1'),('live_resolve',2)]}
        for file,specs in helpers.items():
            path=folder/file
            if not path.exists():
                matches={digest:source for source,digest in trusted.items() if source.name==file};assert len(matches)==1,(file,matches)
                source=next(iter(matches.values()));assert sha(source)==trusted[source];path.write_bytes(source.read_bytes())
            body=path.read_text()
            for fn,index in specs:body=instrument(body,fn,index)
            if file=='live_instance.inc':body=replace(body,'    LQ_LIVE_PROFILE(3);','    LQ_LIVE_PROFILE(3);\n    {LqLiveProfileScope floor=lq_live_profile_begin(19);lq_live_profile_end(&floor);}')
            if file=='live_engine.inc':
                body=replace(body,'g_assert(!live_api_entry);live_api_entry=true;',
                    'g_assert(!live_api_entry);live_api_entry=true;lq_live_profile_future=c->operation==1 && c->future;')
                body=replace(body,'live_api_entry=false;return status;','live_api_entry=false;lq_live_profile_future=false;return status;')
            path.write_bytes(body.encode())
        variants[name]=[]
        for file,source in originals.items():
            body=source.read_text();body=replace(body,'#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "live_native_profile.h"')
            if file=='arm_engine.c':
                body=replace(body,'struct LqCpu {','__thread LqLiveProfileSlot lq_live_profile_slots[LQ_LIVE_PROFILE_COUNT];\n__thread int64_t lq_live_profile_frequency;\n__thread bool lq_live_profile_future;\nstruct LqCpu {')
                body=instrument(body,'dispatch',14)
                body=replace(body,'    Call *c=opaque;','    Call *c=opaque;\n    _Static_assert(CHECKPOINT_COMMIT_PREFIX==25,"operation layout");\n    LqLiveProfileScope operation __attribute__((cleanup(lq_live_profile_end)))=lq_live_profile_begin(28+c->op);')
                body=replace(body,'if(!status){g_free(cpu);*slot=NULL;}','if(!status){lq_live_profile_dump();g_free(cpu);*slot=NULL;}')
            elif file=='arm_instance.c':
                for fn,index in (('lq_tcg_arm_instance_native_sync',15),('lq_tcg_arm_instance_run',16),('operation_begin',21)):body=instrument(body,fn,index)
            elif file=='arm_slice.c':body=instrument(body,'lq_tcg_arm_run_slice',17)
            elif file=='arm_run.c':
                body=replace(body,'        int exception = scope->execute(cpu);',
                    '        LqLiveProfileScope execution=lq_live_profile_begin(18);\n        int exception = scope->execute(cpu);lq_live_profile_end(&execution);\n'
                    '        lq_live_profile_attribute(&execution,(lq_live_profile_future?24:26)+(scope->runner->io->mmio_exit?0:1));')
            target=folder/file;target.write_bytes(body.encode());variants[name].append(dict(original=str(source),source=str(target)))
    for file in out.rglob('*'):
        if file.is_file() and file.name!='parent-native.json':generated[str(file)]=sha(file)
    save(out/'plan.json',dict(files=generated,variants=variants,diagnosticOnly=True,throughputEvidence=False))
    save(out/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (a.native,own/'prepare_live_native_profile.py',own/'live_native_profile.h')},
        sourceFiles=generated,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'),diagnosticOnly=True,throughputEvidence=False))
    print(json.dumps(dict(passed=True,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'))))


if __name__=='__main__':main()
