"""Add a bounded exclusive owner entry without removing native sync/guards.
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
    engine=next(compiled_source(row) for row in native['commands'] if '-c' in row['command'] and compiled_source(row).name=='arm_engine.c')
    variants={}
    for variant,skip in (('fast',0),('no-exit-epoch',1)):
        folder=out/variant;folder.mkdir()
        for file in engine.parent.iterdir():
            if file.suffix in ('.h','.inc') and file.resolve() in trusted:
                assert sha(file)==trusted[file.resolve()];(folder/file.name).write_bytes(file.read_bytes())
        for name in ('persistent_owner_api.h','persistent_owner_engine.inc'):(folder/name).write_bytes((own/name).read_bytes())
        body=replace(engine.read_text(),'struct LqCpu {','struct LqCpu {\n    uint64_t persistent_epoch;')
        body=replace(body,'static int dispatch(LqTcgArmInstance *in,void *opaque)',
            'static __thread bool persistent_clock_clean;\nstatic int persistent_sync(LqTcgArmInstance *);\nstatic int dispatch(LqTcgArmInstance *in,void *opaque)')
        assert body.count('lq_tcg_arm_instance_native_sync(in)')==3
        body=body.replace('lq_tcg_arm_instance_native_sync(in)','persistent_sync(in)')
        body=replace(body,'        status=lq_tcg_arm_instance_run(in,c->value,tcg_cpu_exec,&answer);',
            '        persistent_clock_clean=false;\n        status=lq_tcg_arm_instance_run(in,c->value,tcg_cpu_exec,&answer);')
        body=replace(body,'        return lq_tcg_arm_instance_native_idle(in,c->value,&c->idle.cycles,&c->idle.wakeup);',
            '        persistent_clock_clean=false;\n        return lq_tcg_arm_instance_native_idle(in,c->value,&c->idle.cycles,&c->idle.wakeup);')
        body=replace(body,'    return cpu && qatomic_load_acquire(&cpu->accepts_exit) && lq_tcg_arm_runtime_request_exit(cpu->runtime);',
            '    if(!cpu || !qatomic_load_acquire(&cpu->accepts_exit))return false;\n    qatomic_fetch_inc(&cpu->persistent_epoch);\n    return lq_tcg_arm_runtime_request_exit(cpu->runtime);')
        body+='\n#include "persistent_owner_engine.inc"\n'
        target=folder/engine.name;target.write_bytes((f'#define LQ_PERSISTENT_SKIP_EXIT {skip}\n'+body).encode())
        variants[variant]=[dict(original=str(engine),source=str(target))]
    definition=out/'persistent.def';definition.write_bytes((linked.read_text()+' lq_test_persistent_owner_api @210\n').encode())
    files={str(f):sha(f) for f in out.rglob('*') if f.is_file() and f.name!='parent-native.json'}
    save(out/'plan.json',dict(files=files,variants=variants,privateExtraExports=[dict(name='lq_test_persistent_owner_api',ordinal=210)],linkDefinition=str(definition)))
    save(out/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (a.native,Path(__file__),own/'persistent_owner_api.h',own/'persistent_owner_engine.inc')},
        sourceFiles=files,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'),productionPromotion=False))
    print(json.dumps(dict(passed=True,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'))))


if __name__=='__main__':main()
