"""Sample run/slice/IRQ/exception costs on the exact combined native graph.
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
    pattern=r'((?:static\s+)?(?:int|bool|void|uint32_t|uint64_t|MemTxResult)\s+'+re.escape(name)+r'\([^{};]*\)\s*\{)'
    body,count=re.subn(pattern,lambda m:m[0]+'\n    OWNED_NATIVE_PROFILE('+str(index)+');',body);assert count==1,(name,count);return body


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
    assert changed==2;native['linkCommand']=next(x['command'] for x in outer['commands'] if x['name']=='fast-link');verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);save(out/'parent-native.json',native)
    own=Path(__file__).parent;trusted={Path(f).resolve():h for group in ('sourceHashes','dependencyHashes','externalHashes') for f,h in native[group].items()}
    names=('arm_engine.c','arm_instance.c','arm_slice.c','arm_run.c','nvic-composed.c','m_helper.c','host_io.c')
    originals={compiled_source(row).name:compiled_source(row) for row in native['commands'] if '-c' in row['command'] and compiled_source(row).name in names};assert len(originals)==7
    variants={}
    for name,stride in (('fast',67),('stride-sixty-one',61)):
        folder=out/name;folder.mkdir()
        for parent in (originals['arm_instance.c'].parent,originals['arm_engine.c'].parent,originals['nvic-composed.c'].parent):
            for file in parent.iterdir():
                if file.suffix in ('.h','.inc') and file.resolve() in trusted and not (folder/file.name).exists():
                    assert sha(file)==trusted[file.resolve()];(folder/file.name).write_bytes(file.read_bytes())
        (folder/'owned_native_profile.h').write_bytes((f'#define LQ_OWNED_NATIVE_STRIDE {stride}\n'+(own/'owned_native_profile.h').read_text()).encode())
        for file,specs in {'owned_mmio_instance.inc':[('owned_mmio_irq',21),('owned_mmio_limit',22)],'owner_domain_io.inc':[('lq_test_owner_syndrome_capture',23)]}.items():
            path=folder/file;body=path.read_text()
            for fn,index in specs:body=instrument(body,fn,index)
            path.write_bytes(body.encode())
        variants[name]=[]
        for file,source in originals.items():
            if file=='nvic-composed.c':
                wrapper=source.read_text();original=Path(re.search(r'#include "([^"]+armv7m_nvic.c)"',wrapper)[1]).resolve()
                assert original in trusted and sha(original)==trusted[original]
                body=replace(original.read_text(),'#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "owned_native_profile.h"')
                local_trace=original.parent/'trace.h';assert local_trace.resolve() in trusted
                body=replace(body,'#include "trace.h"','#include "'+local_trace.as_posix()+'"')
                for fn,index in (('nvic_recompute_state',9),('nvic_irq_update',10),('armv7m_nvic_acknowledge_irq',11),('armv7m_nvic_complete_irq',12),('do_armv7m_nvic_set_pending',13),('set_irq_level',14)):body=instrument(body,fn,index)
                target=folder/'armv7m_nvic.c';target.write_bytes(body.encode())
                line=wrapper.splitlines()[0];wrapper=replace(wrapper,line,'#include "'+target.as_posix()+'"')
                target=folder/file;target.write_bytes(wrapper.encode());variants[name].append(dict(original=str(source),source=str(target)));continue
            body=replace(source.read_text(),'#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "owned_native_profile.h"')
            if file=='arm_engine.c':
                body=replace(body,'struct LqCpu {','__thread OwnedNativeSlot lq_owned_native_slots[LQ_OWNED_NATIVE_PHASES];\n__thread int64_t lq_owned_native_frequency;\nstruct LqCpu {')
                for fn,index in (('engine_run',0),('dispatch',1),('engine_idle',24)):body=instrument(body,fn,index)
                body=replace(body,'if(!status){g_free(cpu);*slot=NULL;}','if(!status){owned_native_dump();g_free(cpu);*slot=NULL;}')
            elif file=='arm_instance.c':
                for fn,index in (('lq_tcg_arm_instance_native_sync',2),('lq_tcg_arm_instance_run',3),('operation_begin',8),('native_idle_locked',25)):body=instrument(body,fn,index)
            elif file=='arm_slice.c':
                body=instrument(body,'lq_tcg_arm_run_slice',4)
                body=replace(body,'    icount_prepare_for_run(cpu, INT64_MAX);','    {OWNED_NATIVE_PROFILE(5);icount_prepare_for_run(cpu, INT64_MAX);}\n    {OwnedNativeScope floor=owned_native_begin(28);owned_native_end(&floor);}')
                body=replace(body,'    icount_process_data(cpu);','    {OWNED_NATIVE_PROFILE(6);icount_process_data(cpu);}')
            elif file=='arm_run.c':body=replace(body,'        int exception = scope->execute(cpu);','        OwnedNativeScope execution=owned_native_begin(7);\n        int exception = scope->execute(cpu);owned_native_end(&execution);')
            elif file=='m_helper.c':
                for fn,index in (('v7m_push_stack',15),('v7m_stack_write',16),('v7m_stack_read',17),('arm_v7m_load_vector',18),('v7m_exception_taken',19),('arm_v7m_cpu_do_interrupt',20)):body=instrument(body,fn,index)
            elif file=='host_io.c':
                body=instrument(body,'write_host',26)
                needle='''    io->host.mmio_write(io->host.opaque, region->base + offset, value,
                        size, cycle, &result);'''
                body=replace(body,needle,'    {OWNED_NATIVE_PROFILE(27);\n'+needle+'\n    }')
            target=folder/file;target.write_bytes(body.encode());variants[name].append(dict(original=str(source),source=str(target)))
    files={str(f):sha(f) for f in out.rglob('*') if f.is_file() and f.name!='parent-native.json'}
    save(out/'plan.json',dict(files=files,variants=variants));save(out/'report.json',dict(passed=True,
        inputs={str(f.resolve()):sha(f) for f in (a.native,Path(__file__),own/'owned_native_profile.h')},sourceFiles=files,
        parent=str(out/'parent-native.json'),plan=str(out/'plan.json'),diagnosticOnly=True,throughputEvidence=False,productionPromotion=False))
    print(json.dumps(dict(passed=True,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'))))


if __name__=='__main__':main()
