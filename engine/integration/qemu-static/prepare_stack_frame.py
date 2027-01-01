"""Compose basic-frame experiments on the verified persistent-owner graph.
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


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());outer=read(a.native);assert outer['passed']
    native=copy.deepcopy(read(a.native.parent/'fast/report.json'));verify(native);base=read(native['nativeReport']);verify(base)
    native['commands']=copy.deepcopy(base['commands']);native['sourceUnits']=base['sourceUnits'];native['sdkRoot']=base['sdkRoot'];changed=0
    for row in outer['commands']:
        if not row['name'].startswith('fast-') or not row['name'].endswith('-compile'):continue
        index=row['name'].split('-')[1];scan=next(x for x in outer['commands'] if x['name']==f'fast-{index}-dependencies');source=compiled_source(row)
        old=next(x for x in native['commands'] if '-c' in x['command'] and compiled_source(x).name==source.name)
        old.update(command=row['command'],dependencies=scan['command'],output=row['command'][row['command'].index('-o')+1],cwd=row['cwd']);changed+=1
    assert changed==3;native['linkCommand']=next(x['command'] for x in outer['commands'] if x['name']=='fast-link');verify(native)
    linked=next(Path(f).resolve() for f in native['linkCommand'] if f.endswith('.def'))
    native['linkInputHashes']={f:h for f,h in native['linkInputHashes'].items() if not f.endswith('.def') or Path(f).resolve()==linked}
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);save(out/'parent-native.json',native)
    own=Path(__file__).parent;trusted={Path(f).resolve():h for group in ('sourceHashes','dependencyHashes','externalHashes') for f,h in native[group].items()}
    names=('arm_instance.c','arm_engine.c','m_helper.c')
    originals={compiled_source(row).name:compiled_source(row) for row in native['commands'] if '-c' in row['command'] and compiled_source(row).name in names};assert len(originals)==3
    variants={}
    for variant,skipmpu,skipdirty in (('fast',0,0),('skip-mpu',1,0),('skip-dirty',0,1),('bulk-dirty',0,0)):
        folder=out/variant;folder.mkdir()
        for parent in (originals['arm_instance.c'].parent,originals['arm_engine.c'].parent):
            for file in parent.iterdir():
                if file.suffix in ('.h','.inc') and file.resolve() in trusted and not (folder/file.name).exists():
                    assert sha(file)==trusted[file.resolve()];(folder/file.name).write_bytes(file.read_bytes())
        for name in ('stack_frame_api.h','stack_frame.h','stack_frame_memory.inc','stack_frame_instance.inc','stack_frame_engine.inc'):
            (folder/name).write_bytes((own/name).read_bytes())
        checkpoint_barrier=Path(__file__).parents[3]/'engine/cpu/tcg/arm_checkpoint_barrier.h'
        (folder/'arm_checkpoint_barrier.h').write_bytes(checkpoint_barrier.read_bytes())
        variants[variant]=[]
        for name,source in originals.items():
            body=source.read_text()
            if name=='arm_instance.c':
                if '#include "stack_frame_instance.inc"' not in body:body+='\n#include "stack_frame_instance.inc"\n'
            elif name=='arm_engine.c':
                if '#include "stack_frame_engine.inc"' not in body:body+='\n#include "stack_frame_engine.inc"\n'
            else:
                if '#include "stack_frame_memory.inc"' not in body:
                    body=replace(body,'static bool v7m_push_stack(ARMCPU *cpu)', '#include "stack_frame_memory.inc"\n\nstatic bool v7m_push_stack(ARMCPU *cpu)')
                    pattern=r'    stacked_ok = stacked_ok &&\n        v7m_stack_write\(cpu, frameptr, env->regs\[0\],.*?xpsr, mmu_idx, STACK_NORMAL\);'
                    match=re.search(pattern,body,re.S);assert match and match[0].count('v7m_stack_write(')==8
                    body=replace(body,match[0],'    if (stacked_ok && !stack_frame_push(cpu,frameptr,mmu_idx,xpsr,framesize==0x20)) {\n'+match[0]+'\n    }')
                    begin=body.index('        /* Pop registers */');head,tail=body[:begin],body[begin:]
                    pattern=r'        pop_ok = pop_ok &&\n.*?&xpsr, frameptr \+ 0x1c, mmu_idx\);'
                    match=re.search(pattern,tail,re.S);assert match and match[0].count('v7m_stack_read(')==8
                    tail=replace(tail,match[0],'        if (pop_ok && !stack_frame_pop(cpu,frameptr,mmu_idx,&xpsr,(excret&R_V7M_EXCRET_FTYPE_MASK)!=0)) {\n'+match[0]+'\n        }');body=head+tail
                else:
                    assert 'stack_frame_push(cpu,frameptr,mmu_idx' in body and 'stack_frame_pop(cpu,frameptr,mmu_idx' in body
                body=f'#define LQ_STACK_SKIP_MPU {skipmpu}\n#define LQ_STACK_SKIP_DIRTY {skipdirty}\n'+body
            target=folder/name;target.write_bytes(body.encode());variants[variant].append(dict(original=str(source),source=str(target)))
        checkpoint=folder/'arm_checkpoint.inc';checkpoint_body=checkpoint.read_text()
        guard='bool lq_tcg_arm_checkpoint_frame_excluded(CPUState *cpu)\n{\n    return cpu && qatomic_read(&cpu->running) && current_cpu==cpu &&\n        qemu_cpu_is_self(cpu) && !arm_checkpoint;\n}\n'
        if 'lq_tcg_arm_checkpoint_frame_excluded' not in checkpoint_body:checkpoint.write_text(checkpoint_body+'\n'+guard,encoding='utf-8')
    definition=out/'stack.def';definitionText=linked.read_text()
    existing=re.findall(r'^\s*lq_test_stack_frame_api\s+@(\d+)\s*$',definitionText,re.M)
    if existing:
        assert len(existing)==1
        extraExports=[]
    else:
        extraExports=[dict(name='lq_test_stack_frame_api',ordinal=max(map(int,re.findall(r'@(\d+)',definitionText)))+1)]
        definitionText+=' '+extraExports[0]['name']+' @'+str(extraExports[0]['ordinal'])+'\n'
    definition.write_bytes(definitionText.encode())
    files={str(f):sha(f) for f in out.rglob('*') if f.is_file() and f.name!='parent-native.json'}
    save(out/'plan.json',dict(files=files,variants=variants,privateExtraExports=extraExports,linkDefinition=str(definition)))
    save(out/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (a.native,Path(__file__),*[own/name for name in ('stack_frame_api.h','stack_frame.h','stack_frame_memory.inc','stack_frame_instance.inc','stack_frame_engine.inc')])},
        sourceFiles=files,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'),productionPromotion=False))
    print(json.dumps(dict(passed=True,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'))))


if __name__=='__main__':main()
