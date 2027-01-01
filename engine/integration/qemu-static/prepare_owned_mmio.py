"""Combine accepted API 208, exact I/O replay and active owned operations 209.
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
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());outer=read(a.native);assert outer['passed']
    native=copy.deepcopy(read(a.native.parent/'fast/report.json'));verify(native);base=read(native['nativeReport']);verify(base)
    native['commands']=copy.deepcopy(base['commands']);native['sourceUnits']=base['sourceUnits'];native['sdkRoot']=base['sdkRoot'];changed=0
    for row in outer['commands']:
        if not row['name'].startswith('fast-') or not row['name'].endswith('-compile'):continue
        index=row['name'].split('-')[1];scan=next(x for x in outer['commands'] if x['name']==f'fast-{index}-dependencies');source=compiled_source(row)
        old=next(x for x in native['commands'] if '-c' in x['command'] and compiled_source(x).name==source.name)
        old.update(command=row['command'],dependencies=scan['command'],output=row['command'][row['command'].index('-o')+1],cwd=row['cwd']);changed+=1
    assert changed==2;native['linkCommand']=next(x['command'] for x in outer['commands'] if x['name']=='fast-link');verify(native)
    linked=next(Path(f).resolve() for f in native['linkCommand'] if f.endswith('.def'))
    native['linkInputHashes']={f:h for f,h in native['linkInputHashes'].items() if not f.endswith('.def') or Path(f).resolve()==linked}
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);save(out/'parent-native.json',native)
    own=Path(__file__).parent;trusted={Path(f).resolve():h for group in ('sourceHashes','dependencyHashes','externalHashes') for f,h in native[group].items()}
    instance=next(compiled_source(row) for row in native['commands'] if '-c' in row['command'] and compiled_source(row).name=='arm_instance.c')
    translate=next(compiled_source(row) for row in native['commands'] if '-c' in row['command'] and compiled_source(row).name=='translate-all.c')
    engine=next(compiled_source(row) for row in native['commands'] if '-c' in row['command'] and compiled_source(row).name=='arm_engine.c')
    variants={}
    for name,skipirq,skiplimit in (('fast',0,0),('no-irq',1,0),('no-limit',0,1)):
        folder=out/name;folder.mkdir()
        for parent in (engine.parent,instance.parent):
            for file in parent.iterdir():
                if file.suffix in ('.h','.inc') and file.resolve() in trusted:
                    assert sha(file)==trusted[file.resolve()];(folder/file.name).write_bytes(file.read_bytes())
        for name_ in ('owner_domain_io.h','owner_domain_io.inc','owned_mmio_api.h','owned_mmio_instance.inc'):(folder/name_).write_bytes((own/name_).read_bytes())
        body=instance.read_text()
        body=replace(body,'int lq_tcg_arm_instance_run(','''static __thread LqTcgArmInstance *lq_owned_mmio_current;
static void owned_mmio_leave(LqTcgArmInstance **slot)
{g_assert(lq_owned_mmio_current==*slot);lq_owned_mmio_current=NULL;}
int lq_tcg_arm_instance_run(''')
        needle='''    if (!instance || instance->phase!=LQ_ARM_INSTANCE_READY)return -EBUSY;
    uint64_t allowed;int reservation_status='''
        body=replace(body,needle,'''    if (!instance || instance->phase!=LQ_ARM_INSTANCE_READY)return -EBUSY;
    g_assert(!lq_owned_mmio_current);
    LqTcgArmInstance *owned_scope __attribute__((cleanup(owned_mmio_leave)))=instance;
    lq_owned_mmio_current=instance;
    uint64_t allowed;int reservation_status=''')
        body+='\n#include "owner_domain_io.inc"\n#include "owned_mmio_instance.inc"\n'
        target=folder/instance.name;target.write_bytes((f'#define LQ_OWNER_SYNDROME 1\n#define LQ_OWNED_SKIP_IRQ {skipirq}\n#define LQ_OWNED_SKIP_LIMIT {skiplimit}\n'+body).encode())
        text=replace(translate.read_text(),'#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "owner_domain_io.h"')
        start=text.index('void cpu_io_recompile(');before,tail=text[:start],text[start:];needle='    cpu_restore_state_from_tb(cpu, tb, retaddr);'
        tail=replace(tail,needle,'    uint32_t owner_syndrome=0;\n    bool owner_preserve=lq_test_owner_syndrome_capture(cpu,&owner_syndrome);\n'+needle+'\n    if(owner_preserve)lq_test_owner_syndrome_restore(cpu,owner_syndrome);')
        translated=folder/translate.name;translated.write_bytes((before+tail).encode())
        variants[name]=[dict(original=str(instance),source=str(target)),dict(original=str(translate),source=str(translated))]
    definition=out/'owned.def';definition.write_bytes((linked.read_text()+' lq_test_owned_mmio_api @209\n').encode())
    files={str(f):sha(f) for f in out.rglob('*') if f.is_file() and f.name!='parent-native.json'}
    save(out/'plan.json',dict(files=files,variants=variants,privateExtraExports=[dict(name='lq_test_owned_mmio_api',ordinal=209)],linkDefinition=str(definition)))
    save(out/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (a.native,Path(__file__),own/'owner_domain_io.h',own/'owner_domain_io.inc',own/'owned_mmio_api.h',own/'owned_mmio_instance.inc')},
        sourceFiles=files,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'),productionPromotion=False))
    print(json.dumps(dict(passed=True,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'))))


if __name__=='__main__':main()
