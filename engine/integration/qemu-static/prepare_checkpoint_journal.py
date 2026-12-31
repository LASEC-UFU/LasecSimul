"""Prepare a private first-write journal over the verified complete v10 graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from test_context_retirement import verify
from test_service_api import sha,save


def replace(text,old,new):
    assert text.count(old)==1,old
    return text.replace(old,new)


def main():
    if not __debug__:raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('native','output'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--controls',action='store_true')
    parser.add_argument('--active-tlb',action='store_true',help='Rearm only valid MMU modes inside the native TLB owner')
    args=parser.parse_args();native=json.loads(args.native.read_text());verify(native)
    assert native['passed'] and native['sourceUnits']==722 and not native['nativeObjectReuse']
    own=Path(__file__).parent;out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (args.native,Path(__file__),own/'checkpoint_journal.h',own/'checkpoint_journal_memory.inc')}
    if args.active_tlb:inputs[str((own/'checkpoint_journal_tlb.inc').resolve())]=sha(own/'checkpoint_journal_tlb.inc')
    originals={}
    for row in native['commands']:
        if '-c' not in row['command']:continue
        file=Path(row['command'][row['command'].index('-c')+1])
        if not file.is_absolute():file=Path(row['cwd'])/file
        if file.name in ('cputlb.c','arm_instance.c','arm_map.c'):originals[file.name]=file.resolve()
    assert len(originals)==3
    checkpoint=next(Path(file) for file in native['dependencyHashes'] if Path(file).name=='arm_checkpoint.inc')
    body=checkpoint.read_text()
    body=replace(body,'#include "direct_checkpoint_capture.h"','#include "direct_checkpoint_capture.h"\n#include "checkpoint_journal.h"')
    body=replace(body,'    s->instance=in;arm_checkpoint=s;*out=s->token;return 0;',
        '    s->instance=in;arm_checkpoint=s;lq_checkpoint_journal_arm(s->memory);*out=s->token;return 0;')
    body=replace(body,'!lq_tcg_arm_checkpoint_direct_memory(s->memory,address,size)',
        '(!lq_tcg_arm_checkpoint_direct_memory(s->memory,address,size) || lq_checkpoint_journal_helper(s->memory,address,size))')
    body+='''
bool lq_checkpoint_journal_tracking(CPUState *cpu)
{return arm_checkpoint && arm_checkpoint->instance->cpu==cpu;}
void lq_checkpoint_journal_before_store(CPUState *cpu,uint64_t ram,unsigned size,uintptr_t ra)
{
    ArmCheckpoint *s=arm_checkpoint;
    if(s && s->instance->cpu==cpu && lq_checkpoint_journal_ram(s->memory,ram,size))
        lq_tcg_arm_checkpoint_before_mmio(cpu,ra);
}
'''
    tlb=originals['cputlb.c'].read_text()
    tlb=tlb.replace('#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "checkpoint_journal.h"',1)
    tlb=replace(tlb,'} else if (cpu_physical_memory_is_clean(iotlb)) {',
        '} else if (cpu_physical_memory_is_clean(iotlb) || lq_checkpoint_journal_tracking(cpu)) {')
    tlb=replace(tlb,'    trace_memory_notdirty_write_access(mem_vaddr, ram_addr, size);',
        '    lq_checkpoint_journal_before_store(cpu,ram_addr,size,retaddr);\n    trace_memory_notdirty_write_access(mem_vaddr, ram_addr, size);')
    if args.active_tlb:tlb+='\n#include "checkpoint_journal_tlb.inc"\n'
    files={};variants={}
    names=['fast','diagnostic']+(['skip-store','skip-fill','skip-arm','skip-helper'] if args.controls else [])
    for name in names:
        folder=out/name;folder.mkdir();substitutions=[]
        header=folder/'checkpoint_journal.h';header.write_bytes((own/header.name).read_bytes());files[str(header)]=sha(header)
        if args.active_tlb:
            file=folder/'checkpoint_journal_tlb.inc';file.write_bytes((own/file.name).read_bytes());files[str(file)]=sha(file)
        memory=folder/'arm_checkpoint_memory.inc'
        memory.write_bytes((('#define LQ_JOURNAL_ACTIVE_TLB 1\n' if args.active_tlb else '')+'#define LQ_JOURNAL_COMPARE '+str(int(name=='diagnostic'))+'\n'+(own/'checkpoint_journal_memory.inc').read_text()).encode())
        files[str(memory)]=sha(memory)
        instance=body
        if name=='skip-arm':instance=replace(instance,'lq_checkpoint_journal_arm(s->memory);','')
        if name=='skip-helper':instance=replace(instance,' || lq_checkpoint_journal_helper(s->memory,address,size)','')
        file=folder/'arm_checkpoint.inc';file.write_bytes(instance.encode());files[str(file)]=sha(file)
        for filename,original in originals.items():
            text=tlb if filename=='cputlb.c' else original.read_text()
            if name=='skip-store' and filename=='cputlb.c':text=replace(text,'    lq_checkpoint_journal_before_store(cpu,ram_addr,size,retaddr);\n','')
            if name=='skip-fill' and filename=='cputlb.c':text=replace(text,' || lq_checkpoint_journal_tracking(cpu)','')
            file=folder/filename;file.write_bytes(text.encode());files[str(file)]=sha(file)
            substitutions.append(dict(original=str(original),source=str(file)))
        variants[name]=substitutions
    save(out/'plan.json',dict(files=files,variants=variants,privateFirstWriteJournal=True,publicApiChanged=False))
    save(out/'report.json',dict(passed=True,inputs=inputs,files=files,variants=names,plan=str(out/'plan.json'),
        originalSources={key:str(value) for key,value in originals.items()},
        nativeReportSha256=sha(args.native),productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,plan=str(out/'plan.json'),variants=names)))


if __name__=='__main__':main()
