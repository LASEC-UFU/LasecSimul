"""Prepare sealed future CPU/RAM results over the checked compact frame graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import re
import shutil
from prepare_compact_frame import compiled_source,replace
from test_context_retirement import verify
from test_service_api import sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('compact','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();compact=json.loads(a.compact.read_text());assert compact['passed']
    base=json.loads(Path(compact['nativeReport']).read_text());verify(base)
    native=copy.deepcopy(json.loads((a.compact.parent/'fast/report.json').read_text()));verify(native)
    native['commands']=copy.deepcopy(base['commands']);native['sdkRoot']=base['sdkRoot'];native['sourceUnits']=base['sourceUnits']
    for row in compact['commands']:
        if not row['name'].startswith('fast-') or not row['name'].endswith('-compile'):continue
        index=row['name'].split('-')[1];scan=next(r for r in compact['commands'] if r['name']==f'fast-{index}-dependencies');source=compiled_source(row)
        original=next(r for r in native['commands'] if '-c' in r['command'] and compiled_source(r).name==source.name)
        original.update(command=row['command'],dependencies=scan['command'],output=row['command'][row['command'].index('-o')+1],cwd=row['cwd'])
    native['linkCommand']=next(r['command'] for r in compact['commands'] if r['name']=='fast-link');verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);save(out/'parent-native.json',native);folder=out/'source';folder.mkdir();own=Path(__file__).parent
    files={};variants=[];helpers=('retained_block.h','retained_memory.h','retained_memory.inc','retained_block_instance.inc','retained_block_engine.inc')
    for name in helpers:
        file=folder/name;file.write_bytes((own/name).read_bytes());files[str(file)]=sha(file)
    instance=next(compiled_source(r) for r in native['commands'] if '-c' in r['command'] and compiled_source(r).name=='arm_instance.c')
    capture=instance.parent/'compact_frame_capture.inc';assert sha(capture)==native['dependencyHashes'][str(capture)]
    text=capture.read_text();text=replace(text,'    status=lq_tcg_clock_capture(cpu,&s->saved_clock);if(status)return status;',
        '    status=retained_capture_clock?0:lq_tcg_clock_capture(cpu,&s->saved_clock);if(status)return status;\n    if(retained_capture_clock)s->saved_clock=*retained_capture_clock;')
    text='static const LqTcgClockSample *retained_capture_clock;\n'+text
    file=folder/capture.name;file.write_bytes(text.encode());files[str(file)]=sha(file)
    # Bring forward own local headers so the copied instance uses the exact
    # same compact checkpoint, journal hooks and ABI helpers as its parent.
    for file in instance.parent.iterdir():
        if file.suffix in ('.h','.inc') and file.name!=capture.name:
            target=folder/file.name;assert not target.exists();target.write_bytes(file.read_bytes());files[str(target)]=sha(target)
    definition=next(Path(file) for file in native['linkInputHashes'] if file.endswith('.def'));ordinal=max(map(int,re.findall(r'@(\d+)',definition.read_text())))+1
    file=out/'checked-arm.def';file.write_bytes((definition.read_text()+' lq_test_retained_block @'+str(ordinal)+'\n').encode());files[str(file)]=sha(file)
    for name in ('arm_instance.c','arm_engine.c','arm_map.c'):
        original=next(compiled_source(r) for r in native['commands'] if '-c' in r['command'] and compiled_source(r).name==name);body=original.read_text()
        if name=='arm_instance.c':body+='\n#include "retained_block_instance.inc"\n'
        elif name=='arm_map.c':body+='\n#include "retained_memory.inc"\n'
        else:
            body=replace(body,'static int dispatch(LqTcgArmInstance *in,void *opaque)',
                'bool lq_test_retained_pending(LqTcgArmInstance *);\nvoid lq_test_retained_release(LqTcgArmInstance *);\nstatic int dispatch(LqTcgArmInstance *in,void *opaque)')
            body=replace(body,'    case RELEASE:return lq_tcg_arm_instance_native_hold(in,false);',
                '    case RELEASE:if(lq_test_retained_pending(in))return -EBUSY;lq_test_retained_release(in);return lq_tcg_arm_instance_native_hold(in,false);')
            body+='\n#include "retained_block_engine.inc"\n'
        file=folder/name;file.write_bytes(body.encode());files[str(file)]=sha(file);variants.append(dict(original=str(original),source=str(file)))
    all_variants=dict(fast=variants)
    for name,helper,macro in [('skip-time','retained_block_instance.inc','LQ_RETAIN_SKIP_TIME'),('skip-bytes','retained_memory.inc','LQ_RETAIN_SKIP_BYTES'),('skip-invalidate','retained_memory.inc','LQ_RETAIN_SKIP_INVALIDATE')]:
        clone=out/name;shutil.copytree(folder,clone);file=clone/helper;file.write_bytes(('#define '+macro+' 1\n').encode()+file.read_bytes())
        for file in clone.iterdir():files[str(file)]=sha(file)
        all_variants[name]=[dict(original=row['original'],source=str(clone/Path(row['source']).name)) for row in variants]
    save(out/'plan.json',dict(files=files,variants=all_variants,linkDefinition=str(out/'checked-arm.def'),privateExtraExports=[dict(name='lq_test_retained_block',ordinal=ordinal)]))
    save(out/'report.json',dict(passed=True,inputs={str(file.resolve()):sha(file) for file in (a.compact,Path(__file__),*[own/name for name in helpers])},files=files,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'))))


if __name__=='__main__':main()
