"""Prepare a native opaque M4F frame over the verified first-write journal.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
from test_context_retirement import verify
from test_service_api import sha,save


def replace(body,old,new):
    assert body.count(old)==1,old
    return body.replace(old,new)


def compiled_source(row):
    path=Path(row['command'][row['command'].index('-c')+1]);return path.resolve() if path.is_absolute() else (Path(row['cwd'])/path).resolve()


def main():
    if not __debug__:raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('base','journal','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();base=json.loads(args.base.read_text());journal=json.loads(args.journal.read_text());verify(base)
    parent=json.loads((args.journal.parent/'fast/report.json').read_text());verify(parent);assert journal['passed'] and journal['rebuiltUnitsPerVariant']['fast']==3
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);native=copy.deepcopy(parent)
    native['commands']=copy.deepcopy(base['commands']);native['sourceUnits']=base['sourceUnits'];native['sdkRoot']=base['sdkRoot']
    replacements=[]
    for row in journal['commands']:
        if not row['name'].startswith('fast-') or not row['name'].endswith('-compile'):continue
        index=row['name'].split('-')[1];scan=next(c for c in journal['commands'] if c['name']==f'fast-{index}-dependencies')
        source=compiled_source(row);original=next(c for c in native['commands'] if '-c' in c['command'] and compiled_source(c).name==source.name)
        original.update(command=row['command'],dependencies=scan['command'],output=row['command'][row['command'].index('-o')+1],cwd=row['cwd']);replacements.append(source)
    assert len(replacements)==3
    native['linkCommand']=next(c['command'] for c in journal['commands'] if c['name']=='fast-link');verify(native);save(out/'parent-native.json',native)
    originals={}
    for row in native['commands']:
        if '-c' not in row['command']:continue
        source=compiled_source(row)
        if source.name=='arm_instance.c':originals['instance']=source
        elif 'nvic' in source.name and 'arm_snapshot_irq.inc' in source.read_text():originals['nvic']=source
    assert set(originals)=={'instance','nvic'}
    checkpoint=next(Path(file) for file in native['dependencyHashes'] if Path(file).name=='arm_checkpoint.inc' and Path(file).parent==originals['instance'].parent)
    body=checkpoint.read_text();start=body.index('typedef struct CheckpointPrefix');end=body.index('typedef struct ArmCheckpoint',start)
    body=body[:start]+body[end:]
    body=replace(body,'    LqTcgArmSnapshotState plan;','    CompactFrame plan;\n    LqTcgArmSnapshotState *reference;')
    body=replace(body,'static ArmCheckpoint *arm_checkpoint;','static ArmCheckpoint *arm_checkpoint;\nstatic __thread ArmCheckpoint compact_frame_pool;')
    body=replace(body,'    ArmCheckpoint *s=g_try_new0(ArmCheckpoint,1);if(!s)return -ENOMEM;',
        '    ArmCheckpoint *s=&compact_frame_pool;s->memory=NULL;s->prefix=NULL;s->reference=NULL;s->token=0;s->instance=NULL;s->deferred=s->deferred_instruction=false;')
    body=replace(body,'    status=lq_direct_checkpoint_capture(&in->runner,&s->plan);',
        '''    status=compact_frame_capture(in,system,&s->plan);
#if LQ_COMPACT_COMPARE
    if(!status){s->reference=g_try_new0(LqTcgArmSnapshotState,1);if(!s->reference)status=-ENOMEM;
        else status=lq_direct_checkpoint_capture(&in->runner,s->reference);}
#endif''')
    body=body.replace('lq_tcg_arm_restore_cpu_plan_check(&in->runner,&s->plan.cpu)','compact_frame_check(in,system,&s->plan)')
    start=body.index('    if(!status && prefix){');end=body.index('    s->maximum_cycles=',start)
    body=body[:start]+'    if(!status && prefix)s->prefix=&s->plan.origin;\n'+body[end:]
    body=body.replace('g_free(s->prefix);g_free(s);','g_free(s->reference);s->reference=NULL;s->prefix=NULL;')
    body=replace(body,'        lq_tcg_arm_checkpoint_cpu_commit(&in->runner,&s->plan.cpu);','        compact_frame_cpu_commit(in,&s->plan);')
    body=replace(body,'        lq_tcg_arm_restore_irq_commit(&system->nvic,&s->plan.controllers);',
        '''        lq_compact_nvic_commit(&system->nvic,&s->plan.origin.nvic);
#if LQ_COMPACT_COMPARE
        LqTcgArmSnapshotState after={0};
        if(lq_direct_checkpoint_capture(&in->runner,&after) || !direct_capture_equal(s->reference,&after)){
            fprintf(stderr,"Compact frame differs from numeric restore oracle\\n");abort();
        }
        static __thread bool reported;
        if(!reported){fprintf(stderr,"compactFrame=restore-equal,CPUARMState:%zu,NVICState:%zu,pool:%zu,prefix-reused\\n",sizeof(CPUARMState),sizeof(NVICState),sizeof(*s));reported=true;}
#endif''')
    body=replace(body,'#include "direct_checkpoint_capture.h"','#include "direct_checkpoint_capture.h"\n#include "compact_frame_capture.inc"')
    own=Path(__file__).parent;files={};variants={}
    for variant in ('fast','diagnostic','corrupt','skip-fpu','skip-mpu'):
        folder=out/variant;folder.mkdir();substitutions=[]
        for name in ('compact_frame.h','compact_frame_capture.inc','compact_frame_irq.inc','compact_frame_synthetic.inc'):
            text=(own/name).read_text()
            if name=='compact_frame.h':
                for header in ('arm_snapshot_internal.h','arm_restore.h'):
                    path=next(Path(file) for file in native['dependencyHashes'] if Path(file).name==header)
                    text=replace(text,'#include "'+header+'"','#include "'+path.as_posix()+'"')
            file=folder/name;file.write_bytes(text.encode());files[str(file)]=sha(file)
        file=folder/'arm_checkpoint.inc';file.write_bytes(('#define LQ_COMPACT_COMPARE '+str(int(variant not in ('fast','skip-fpu')))+'\n#define LQ_COMPACT_CORRUPT_R7 '+str(int(variant=='corrupt'))+'\n#define LQ_COMPACT_SKIP_FPU '+str(int(variant=='skip-fpu'))+'\n#define LQ_COMPACT_SKIP_MPU '+str(int(variant=='skip-mpu'))+'\n'+body).encode());files[str(file)]=sha(file)
        for kind,original in originals.items():
            text=original.read_text()
            if kind=='nvic':text+='\n#include "compact_frame_irq.inc"\n'
            file=folder/original.name;file.write_bytes(text.encode());files[str(file)]=sha(file);substitutions.append(dict(original=str(original),source=str(file)))
        variants[variant]=substitutions
    inputs={str(file.resolve()):sha(file) for file in (args.base,args.journal,Path(__file__),*[own/name for name in ('compact_frame.h','compact_frame_capture.inc','compact_frame_irq.inc','compact_frame_synthetic.inc')])}
    save(out/'plan.json',dict(files=files,variants=variants,diagnosticMarker='Compact frame differs from numeric restore oracle'))
    save(out/'report.json',dict(passed=True,inputs=inputs,files=files,parentNative=str(out/'parent-native.json'),plan=str(out/'plan.json'),
        nativeObjectReuse=True,rebuiltUnitsPerVariant=2,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'))))


if __name__=='__main__':main()
