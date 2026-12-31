"""Prepare a private direct-plan checkpoint experiment, retaining the old oracle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shutil
from test_context_retirement import verify
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--native',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args();native=json.loads(args.native.read_text());verify(native)
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (args.native,Path(__file__),Path(__file__).with_name('test_context_retirement.py'))}
    originals={}
    for row in native['commands']:
        if '-c' not in row['command']:continue
        source=Path(row['command'][row['command'].index('-c')+1]).resolve()
        if source.name in ('arm_instance.c','arm_snapshot.c','ptimer-composed.c','arm_map.c','arm_restore_cpu.c'):originals[source.name]=source
        elif 'nvic' in source.name:
            text=source.read_text(encoding='utf-8')
            if 'arm_snapshot_irq.inc' in text or 'int lq_tcg_arm_snapshot_irq(' in text:originals['nvic']=source
    assert set(originals)=={'arm_instance.c','arm_snapshot.c','ptimer-composed.c','nvic','arm_map.c','arm_restore_cpu.c'},originals
    checkpoint=next(Path(file).resolve() for file in native['dependencyHashes'] if Path(file).name=='arm_checkpoint.inc')
    checkpoint_body=checkpoint.read_text(encoding='utf-8')
    marker='''    size_t size=0;uint8_t *blob=NULL;
    status=lq_tcg_arm_snapshot_capture(&in->runner,&blob,&size);
    if(!status)status=lq_tcg_arm_snapshot_state(&in->runner,blob,size,&s->plan);
    g_free(blob);'''
    assert checkpoint_body.count(marker)==1
    checkpoint_body=checkpoint_body.replace(marker,'    status=lq_direct_checkpoint_capture(&in->runner,&s->plan);')
    checkpoint_body='#include "direct_checkpoint_capture.h"\n'+checkpoint_body
    memory=next(Path(file).resolve() for file in native['dependencyHashes'] if Path(file).name=='arm_checkpoint_memory.inc')
    memory_body=memory.read_text(encoding='utf-8')
    marker='''    /* The following CPU commit flushes TB and TLB, including speculative
     * translations of restored executable SRAM and its mapped aliases. */'''
    assert memory_body.count(marker)==1
    memory_body=memory_body.replace(marker,'''    /* Restore every translated backing alias that overlaps copied bytes.
     * Guest physical addresses are NOT TCG's RAMBlock addresses. Read-only
     * executable aliases have no copy of their own and must be included. */
    for(size_t i=0;i<s->count;++i){
        const CheckpointMemoryRegion *view=&s->regions[i];if(!view->host)continue;
        bool restored=false;const uintptr_t a=(uintptr_t)view->host;
        for(size_t j=0;j<s->count && !restored;++j){
            const CheckpointMemoryRegion *copy=&s->regions[j];if(!copy->copy)continue;
            const uintptr_t b=(uintptr_t)copy->host;
            restored=a>=b?a-b<copy->size:b-a<view->size;
        }
        if(restored){
            const ram_addr_t backing=memory_region_get_ram_addr(&view->region->mr);
            tb_invalidate_phys_range(backing,backing+view->size-1);
        }
    }
    /* CPU restore still flushes the TLB and rebuilds architectural flags.
     * Public load retains its global TB flush; checkpoint rollback uses the
     * prevalidated selective invalidations above. */''')
    files={};variants={}
    helpers=('direct_checkpoint_capture.h','direct_checkpoint_capture.inc','direct_checkpoint_compare.inc',
             'direct_checkpoint_irq.inc','direct_checkpoint_ptimer.inc','direct_checkpoint_synthetic.inc')
    for variant in ('fast','diagnostic','corrupt','drop-alias'):
        folder=out/variant;folder.mkdir();substitutions=[]
        for name in helpers:
            file=ROOT/'engine/cpu/tcg'/name;inputs[str(file.resolve())]=sha(file);shutil.copy2(file,folder/name);files[str(folder/name)]=sha(folder/name)
        target=folder/'arm_checkpoint.inc';target.write_bytes(checkpoint_body.encode());files[str(target)]=sha(target)
        target=folder/'arm_checkpoint_memory.inc';text=memory_body
        if variant=='drop-alias':
            assert text.count('        if(restored){')==1
            text=text.replace('        if(restored){','        if(restored && view->copy){')
        target.write_bytes(text.encode());files[str(target)]=sha(target)
        for name,original in originals.items():
            body=original.read_text(encoding='utf-8');target=folder/original.name
            include={'arm_snapshot.c':'direct_checkpoint_capture.inc','ptimer-composed.c':'direct_checkpoint_ptimer.inc','nvic':'direct_checkpoint_irq.inc'}.get(name)
            if name=='arm_snapshot.c':
                body='#define LQ_DIRECT_CAPTURE_COMPARE '+str(int(variant!='fast'))+'\n#define LQ_DIRECT_CAPTURE_CORRUPT '+str(int(variant=='corrupt'))+'\n'+body
            if include:body+='\n#include "'+include+'"\n'
            if name=='arm_instance.c':assert '#include "arm_checkpoint.inc"' in body
            if name=='arm_map.c':assert '#include "arm_checkpoint_memory.inc"' in body
            if name=='arm_restore_cpu.c':
                assert 'bool keep_exit' in body and body.count('tlb_flush(cpu);tb_flush(cpu);')==1
                body=body.replace('tlb_flush(cpu);tb_flush(cpu);','tlb_flush(cpu);if(!keep_exit)tb_flush(cpu);')
            target.write_bytes(body.encode('utf-8'));files[str(target)]=sha(target)
            substitutions.append(dict(original=str(original),source=str(target)))
        variants[variant]=substitutions
    for file,digest in inputs.items():assert sha(file)==digest,file
    save(out/'plan.json',dict(files=files,variants=variants,diagnosticMarker='Direct checkpoint plan differs from serialized reference',
        privateDirectCapture=True,publicSnapshotChanged=False,ramCopyUnchanged=True,selectiveTbRollback=True))
    save(out/'report.json',dict(passed=True,inputs=inputs,files=files,variants=list(variants),plan=str(out/'plan.json'),
        nativeReportSha256=sha(args.native),productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,plan=str(out/'plan.json'),variants=list(variants))))


if __name__=='__main__':main()
