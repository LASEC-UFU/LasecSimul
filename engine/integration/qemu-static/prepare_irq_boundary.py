"""Rebase the verified live provider and prepare a separate instruction frame.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
from prepare_compact_frame import compiled_source,replace
from test_service_api import sha,save
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();outer=json.loads(a.native.read_text());assert outer['passed']
    native=copy.deepcopy(json.loads((a.native.parent/'fast/report.json').read_text()));verify(native)
    base=json.loads(Path(native['nativeReport']).read_text());verify(base)
    native['commands']=copy.deepcopy(base['commands']);native['sdkRoot']=base['sdkRoot'];native['sourceUnits']=base['sourceUnits']
    replaced=[]
    for row in outer['commands']:
        if not row['name'].startswith('fast-') or not row['name'].endswith('-compile'):continue
        index=row['name'].split('-')[1];scan=next(x for x in outer['commands'] if x['name']==f'fast-{index}-dependencies');source=compiled_source(row)
        old=next(x for x in native['commands'] if '-c' in x['command'] and compiled_source(x).name==source.name)
        old.update(command=row['command'],dependencies=scan['command'],output=row['command'][row['command'].index('-o')+1],cwd=row['cwd']);replaced.append(source)
    assert len(replaced)==4
    native['linkCommand']=next(x['command'] for x in outer['commands'] if x['name']=='fast-link');verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);save(out/'parent-native.json',native)
    own=Path(__file__).parent;folder=out/'source';folder.mkdir();files={}
    instance=next(compiled_source(x) for x in native['commands'] if '-c' in x['command'] and compiled_source(x).name=='arm_instance.c')
    trusted={Path(f).resolve():digest for group in ('sourceHashes','dependencyHashes','externalHashes') for f,digest in native[group].items()}
    for file in instance.parent.iterdir():
        if file.suffix in ('.h','.inc') and file.resolve() in trusted:
            assert sha(file)==trusted[file.resolve()];(folder/file.name).write_bytes(file.read_bytes())
    for name in ('irq_boundary.h','irq_boundary.inc','irq_boundary_memory.inc'):(folder/name).write_bytes((own/name).read_bytes())
    file=folder/'arm_checkpoint.inc';body=file.read_text()
    body=replace(body,'    CheckpointPrefix *prefix;','    CheckpointPrefix *prefix;\n    CheckpointPrefix boundary;\n    ARMv7MState *boundary_system;\n    bool boundary_verified,io_syndrome_valid;\n    uint32_t boundary_syndrome,io_syndrome;')
    body=replace(body,'s->deferred=s->deferred_instruction=false;','s->deferred=s->deferred_instruction=s->boundary_verified=s->io_syndrome_valid=false;s->boundary_system=system;')
    body=replace(body,'    return lq_tcg_arm_snapshot_context(&in->runner,system);',
        '''#if LQ_IRQ_CACHED_CONTEXT
    /* The full quiescent context was checked before opening this live frame.
     * No topology/MMIO mutation can cross its frozen transaction. Preserve
     * owner, phase, queued-work (above) and quiescent counter checks here. */
    if(arm_checkpoint && arm_checkpoint->instance==in && lq_live_memory_bound(in->cpu)){
        CPUState *cpu=in->cpu;ARMv7MState *cached=arm_checkpoint->boundary_system;
        if(!cached || cached->cpu!=ARM_CPU(cpu) || ARM_CPU(cpu)->env.nvic!=&cached->nvic ||
           qatomic_read(&cpu->running) || in->io.active || cpu->icount_budget<0 || cpu->icount_extra<0 ||
           (uint64_t)cpu->icount_budget!=(uint64_t)cpu->neg.icount_decr.u16.low+cpu->icount_extra)return -EINVAL;
        *system=cached;return 0;
    }
#endif
    return lq_tcg_arm_snapshot_context(&in->runner,system);''')
    body=replace(body,'void lq_tcg_arm_checkpoint_before_helper_memory(','#include "irq_boundary.inc"\nvoid lq_tcg_arm_checkpoint_before_helper_memory(')
    file.write_bytes(body.encode())
    file=folder/'live_instance.inc';body=file.read_text()
    body=replace(body,'const uint32_t syndrome=s->plan.origin.cpu.exception.syndrome;',
        'const uint32_t syndrome=s->boundary_verified?s->boundary_syndrome:s->plan.origin.cpu.exception.syndrome;')
    file.write_bytes(body.encode())
    tlb=next(compiled_source(x) for x in native['commands'] if '-c' in x['command'] and compiled_source(x).name=='cputlb.c')
    body=tlb.read_text();body=replace(body,'#include "checkpoint_journal.h"','#include "checkpoint_journal.h"\n#include "irq_boundary.h"')
    assert body.count('        cpu_io_recompile(cpu, retaddr);')==2
    body=body.replace('        cpu_io_recompile(cpu, retaddr);','        lq_test_checkpoint_before_recompile(cpu);\n        cpu_io_recompile(cpu, retaddr);')
    start=body.index('static uint64_t int_st_mmio_leN(');tail=body[start:]
    tail=replace(tail,'    lq_tcg_arm_checkpoint_before_mmio(cpu,ra);',
        '    lq_test_checkpoint_mmio_boundary(cpu,mr,ra,addr,size);\n    lq_tcg_arm_checkpoint_before_mmio(cpu,ra);')
    body=body[:start]+tail;tlbCopy=folder/tlb.name;tlbCopy.write_bytes(body.encode())
    mapping=next(compiled_source(x) for x in native['commands'] if '-c' in x['command'] and compiled_source(x).name=='arm_map.c')
    variants={}
    for name,enabled,corrupt,cached in (('fast',1,0,1),('uncached',1,0,0),('cache-only',0,0,1),('strict',0,0,0),('corrupt-origin',1,1,1)):
        target=out/name;target.mkdir();source=target/instance.name
        source.write_bytes((f'#define LQ_IRQ_BOUNDARY {enabled}\n#define LQ_IRQ_CORRUPT_ORIGIN {corrupt}\n#define LQ_IRQ_CACHED_CONTEXT {cached}\n'+instance.read_text()).encode())
        # Quoted helpers must resolve to this immutable generation first.
        for file in folder.iterdir():
            if file.suffix in ('.h','.inc'):(target/file.name).write_bytes(file.read_bytes())
        tlbVariant=target/tlb.name;tlbVariant.write_bytes(tlbCopy.read_bytes())
        mapVariant=target/mapping.name;mapVariant.write_bytes((mapping.read_text()+'\n#include "irq_boundary_memory.inc"\n').encode())
        variants[name]=[dict(original=str(instance),source=str(source)),dict(original=str(tlb),source=str(tlbVariant)),dict(original=str(mapping),source=str(mapVariant))]
    for file in out.rglob('*'):
        if file.is_file() and file.name!='parent-native.json':files[str(file)]=sha(file)
    save(out/'plan.json',dict(files=files,variants=variants,privateInstructionBoundary=True,productionPromotion=False))
    save(out/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (a.native,own/'prepare_irq_boundary.py',own/'irq_boundary.h',own/'irq_boundary.inc')},
        parent=str(out/'parent-native.json'),plan=str(out/'plan.json'),sourceFiles=files,nativeUnitsPerVariant=3,productionPromotion=False))
    print(json.dumps(dict(passed=True,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'))))


if __name__=='__main__':main()
