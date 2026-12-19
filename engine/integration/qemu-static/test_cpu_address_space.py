"""Observed submissions of the real CPU address-space teardown API.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess

sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()


def test(build,expect_duplicate,reference_physmem=None,fixture_override=None):
    fixture=fixture_override or Path(__file__).with_name('cpu-address-space-test.c')
    entry=next(e for e in json.loads((build/'compile_commands.json').read_text()) if e['file'].replace('\\','/').endswith('/system/main.c'))
    command=entry.get('arguments') or shlex.split(entry['command'])
    obj=build/'lqemu-cpu-address-space-test.obj'
    for flag,value in [('-c',str(fixture)),('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))]:
        if flag in command:command[command.index(flag)+1]=value
    subprocess.run(command,cwd=entry['directory'],check=True)
    objects=shlex.split((build/'lqemu.rsp').read_text());main=[n for n in objects if n.endswith('system_main.c.obj')]
    if len(main)!=1:raise ValueError('main object not unique')
    objects[objects.index(main[0])]=str(obj)
    if reference_physmem:
        physical=[n for n in objects if n.endswith('system_physmem.c.obj')]
        if len(physical)!=1:raise ValueError('physical backend object not unique')
        entry_physical=next(e for e in json.loads((build/'compile_commands.json').read_text()) if e.get('output')==physical[0])
        physical_command=entry_physical.get('arguments') or shlex.split(entry_physical['command'])
        # Replacing the source location must preserve its quoted-include search.
        original_directory=(Path(entry_physical['directory'])/entry_physical['file']).resolve().parent
        physical_command[1:1]=['-iquote',str(original_directory)]
        reference_obj=build/'lqemu-cpu-address-space-reference-physmem.obj'
        for flag,value in [('-c',str(reference_physmem)),('-o',str(reference_obj)),('-MF',str(reference_obj)+'.d'),('-MQ',str(reference_obj))]:
            if flag in physical_command:physical_command[physical_command.index(flag)+1]=value
        subprocess.run(physical_command,cwd=entry_physical['directory'],check=True)
        objects[objects.index(physical[0])]=str(reference_obj)
    rsp=build/'lqemu-cpu-address-space-test.rsp';rsp.write_text(' '.join(shlex.quote(n) for n in objects))
    target=re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',(build/'build.ninja').read_text(),re.M)
    flags=re.search(r'^ LINK_ARGS = (.+)$',target[1],re.M)[1]
    exe=build/('lqemu-cpu-address-space-reference-component-test.exe' if reference_physmem else 'lqemu-cpu-address-space-test.exe')
    owner_wrapper=['-Wl,--wrap=memory_listener_unregister'] if '__wrap_memory_listener_unregister' in fixture.read_text() else []
    subprocess.run(['cc','-m64','@'+str(rsp),*shlex.split(flags),'-Wl,--wrap=call_rcu1',
        *owner_wrapper,'-o',str(exe)],cwd=build,check=True)
    run=subprocess.run([str(exe),'-M','stm32f405-simul','-S','-nodefaults','-display','none','-monitor','none','-serial','null'],
                       cwd=build,env=os.environ,capture_output=True,text=True,timeout=60)
    output=run.stdout+run.stderr;print(output)
    marker=re.search(r'CPU address-space retirement: checks=(\d+) submissions=(\d+) duplicates=(\d+) retired=(\d+) freed=(\d+)',output)
    result={'returncode':run.returncode,'output':output,'fixtureSha256':sha(fixture),'fixtureObjectSha256':sha(obj),
            'executableSha256':sha(exe),'dllSha256':sha(build/'lqemu-arm.dll'),'exeSha256':sha(build/'qemu-system-arm.exe'),
            'expectedDuplicate':expect_duplicate,
            'producerMode':'reference-physmem-component' if reference_physmem else 'current',
            'scope':'intercepted submission identity probe on the real CPU-AS API; safe batches replayed into live RCU; no firmware execution, unsafe reference batch withheld'}
    if marker:result.update(dict(zip(['checks','submissions','duplicates','retired','freed'],map(int,marker.groups()))))
    if reference_physmem:
        result['referencePhysmemSha256']=sha(reference_physmem)
        result['referencePhysmemObjectSha256']=sha(reference_obj)
        result['referenceCompileCommandSha256']=hashlib.sha256(json.dumps(physical_command).encode()).hexdigest()
    result['passed']=run.returncode==0 and bool(marker) and result['duplicates']==int(expect_duplicate) and result['retired']==int(not expect_duplicate) and result['freed']==int(not expect_duplicate)
    if fixture_override is None:
        result['ownerBarriersCompleted']=2 if 'CPU address-space owner barriers: completed=2 initial=1 unregister=1' in output else 0
        result['passed']=result['passed'] and result['ownerBarriersCompleted']==2
    return result



if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=Path)
    parser.add_argument('--expect-duplicate',choices=['0','1'],required=True)
    parser.add_argument('--reference-physmem',type=Path)
    parser.add_argument('--fixture',type=Path,help='alternate probe source, including the frozen before-drain reference')
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args();result=test(args.build.resolve(),args.expect_duplicate=='1',
        args.reference_physmem.resolve() if args.reference_physmem else None,args.fixture.resolve() if args.fixture else None)
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    raise SystemExit(0 if result['passed'] else 1)
