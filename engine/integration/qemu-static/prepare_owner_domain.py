"""Prepare M-profile I/O syndrome preservation without a second icount restore.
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
    assert changed==3;native['linkCommand']=next(x['command'] for x in outer['commands'] if x['name']=='fast-link');verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);save(out/'parent-native.json',native)
    own=Path(__file__).parent;trusted={Path(f).resolve():h for group in ('sourceHashes','dependencyHashes','externalHashes') for f,h in native[group].items()}
    instance=next(compiled_source(x) for x in native['commands'] if '-c' in x['command'] and compiled_source(x).name=='arm_instance.c')
    translate=next(compiled_source(x) for x in native['commands'] if '-c' in x['command'] and compiled_source(x).name=='translate-all.c')
    variants={}
    for name,enabled in (('fast',1),('strict',0)):
        folder=out/name;folder.mkdir()
        for file in instance.parent.iterdir():
            if file.suffix in ('.h','.inc') and file.resolve() in trusted:
                assert sha(file)==trusted[file.resolve()];(folder/file.name).write_bytes(file.read_bytes())
        for name_ in ('owner_domain_io.h','owner_domain_io.inc'):(folder/name_).write_bytes((own/name_).read_bytes())
        target=folder/instance.name;target.write_bytes((f'#define LQ_OWNER_SYNDROME {enabled}\n'+instance.read_text()+'\n#include "owner_domain_io.inc"\n').encode())
        body=replace(translate.read_text(),'#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "owner_domain_io.h"')
        needle='    cpu_restore_state_from_tb(cpu, tb, retaddr);'
        # The same spelling also occurs outside cpu_io_recompile. Modify only
        # the named function, leaving actual guest-fault restoration intact.
        start=body.index('void cpu_io_recompile(');before,tail=body[:start],body[start:]
        tail=replace(tail,needle,'    uint32_t owner_syndrome=0;\n    bool owner_preserve=lq_test_owner_syndrome_capture(cpu,&owner_syndrome);\n'+needle+'\n    if(owner_preserve)lq_test_owner_syndrome_restore(cpu,owner_syndrome);')
        target_translate=folder/translate.name;target_translate.write_bytes((before+tail).encode())
        variants[name]=[dict(original=str(instance),source=str(target)),dict(original=str(translate),source=str(target_translate))]
    files={str(f):sha(f) for f in out.rglob('*') if f.is_file() and f.name!='parent-native.json'}
    save(out/'plan.json',dict(files=files,variants=variants));save(out/'report.json',dict(passed=True,
        inputs={str(f.resolve()):sha(f) for f in (a.native,Path(__file__),own/'owner_domain_io.h',own/'owner_domain_io.inc')},
        sourceFiles=files,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'),productionPromotion=False))
    print(json.dumps(dict(passed=True,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'))))


if __name__=='__main__':main()
