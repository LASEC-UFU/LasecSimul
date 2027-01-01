"""Add an owner-combined private accepted-state API to the measured boundary.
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
    linked_definition=next(Path(f).resolve() for f in native['linkCommand'] if f.endswith('.def'))
    native['linkInputHashes']={f:h for f,h in native['linkInputHashes'].items() if not f.endswith('.def') or Path(f).resolve()==linked_definition}
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);save(out/'parent-native.json',native)
    own=Path(__file__).parent;trusted={Path(f).resolve():h for group in ('sourceHashes','dependencyHashes','externalHashes') for f,h in native[group].items()}
    source=next(compiled_source(x) for x in native['commands'] if '-c' in x['command'] and compiled_source(x).name=='arm_engine.c')
    instance=next(compiled_source(x) for x in native['commands'] if '-c' in x['command'] and compiled_source(x).name=='arm_instance.c')
    variants={}
    for name,corrupt,stale in (('fast',0,0),('corrupt-pc',1,0),('stale-revision',0,1)):
        folder=out/name;folder.mkdir()
        for parent in (source.parent,instance.parent):
            for file in parent.iterdir():
                if file.suffix in ('.h','.inc') and file.resolve() in trusted:
                    assert sha(file)==trusted[file.resolve()];(folder/file.name).write_bytes(file.read_bytes())
        for name_ in ('live_accepted_state.h','live_accepted_engine.inc','live_accepted_instance.inc'):(folder/name_).write_bytes((own/name_).read_bytes())
        body=replace(source.read_text(),'struct LqCpu {','struct LqCpu {\n    uint64_t accepted_sequence;')
        body+= '\n#include "live_accepted_engine.inc"\n'
        target=folder/source.name;target.write_bytes((f'#define LQ_ACCEPTED_CORRUPT_PC {corrupt}\n#define LQ_ACCEPTED_STALE_REVISION {stale}\n'+body).encode())
        target_instance=folder/instance.name;target_instance.write_bytes((instance.read_text()+'\n#include "live_accepted_instance.inc"\n').encode())
        variants[name]=[dict(original=str(source),source=str(target)),dict(original=str(instance),source=str(target_instance))]
    original=next(Path(f).resolve() for f in native['linkInputHashes'] if f.endswith('.def'))
    definition=out/'accepted.def';definition.write_bytes((original.read_text()+' lq_test_live_accepted_api @208\n').encode())
    generated={str(f):sha(f) for f in out.rglob('*') if f.is_file() and f.name!='parent-native.json'}
    plan=dict(files=generated,variants=variants,privateExtraExports=[dict(name='lq_test_live_accepted_api',ordinal=208)],linkDefinition=str(definition))
    save(out/'plan.json',plan);save(out/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (a.native,Path(__file__),own/'live_accepted_state.h',own/'live_accepted_engine.inc',own/'live_accepted_instance.inc')},
        sourceFiles=generated,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'),productionPromotion=False))
    print(json.dumps(dict(passed=True,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'))))


if __name__=='__main__':main()
