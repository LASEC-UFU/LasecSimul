"""Full-runtime contracts for serializer callbacks, padding and unused EEPROM.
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


def test(build,expect_eeprom):
    fixture=Path(__file__).with_name('profile-interfaces-test.c')
    entry=next(e for e in json.loads((build/'compile_commands.json').read_text()) if e['file'].replace('\\','/').endswith('/system/main.c'))
    command=entry.get('arguments') or shlex.split(entry['command'])
    obj=build/'lqemu-profile-interfaces-test.obj'
    for flag,value in [('-c',str(fixture)),('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))]:
        if flag in command:command[command.index(flag)+1]=value
    subprocess.run(command,cwd=entry['directory'],check=True)
    objects=shlex.split((build/'lqemu.rsp').read_text());main=[n for n in objects if n.endswith('system_main.c.obj')]
    if len(main)!=1:raise ValueError('main object not unique')
    objects[objects.index(main[0])]=str(obj)
    rsp=build/'lqemu-profile-interfaces-test.rsp';rsp.write_text(' '.join(shlex.quote(n) for n in objects))
    target=re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',(build/'build.ninja').read_text(),re.M)
    flags=re.search(r'^ LINK_ARGS = (.+)$',target[1],re.M)[1]
    exe=build/'lqemu-profile-interfaces-test.exe'
    subprocess.run(['cc','-m64','@'+str(rsp),*shlex.split(flags),'-o',str(exe)],cwd=build,check=True)
    run=subprocess.run([str(exe),'-M','stm32f405-simul','-S','-nodefaults','-display','none','-monitor','none','-serial','null'],
                       cwd=build,env=dict(os.environ,LQEMU_INTERFACE_EEPROM=str(int(expect_eeprom))),capture_output=True,text=True,timeout=60)
    output=run.stdout+run.stderr;print(output)
    marker=re.search(r'profile interfaces: checks=(\d+) digest=([0-9a-f]+) padding=8256 callbacks=17 eeprom=([\w-]+)',output)
    layout=re.search(r'profile interface layout: (\{[^\n]+\})',output)
    source=(Path(entry['directory'])/entry['file']).resolve().parents[1]
    return {'passed':run.returncode==0 and bool(marker) and bool(layout),'returncode':run.returncode,'output':output,
            'checks':int(marker[1]) if marker else 0,'digest':marker[2] if marker else None,'eeprom':marker[3] if marker else None,
            'layout':json.loads(layout[1]) if layout else None,'fixtureSha256':sha(fixture),'fixtureObjectSha256':sha(obj),
            'executableSha256':sha(exe),'dllSha256':sha(build/'lqemu-arm.dll'),'exeSha256':sha(build/'qemu-system-arm.exe'),
            'registrationHeaderSha256':sha(source/'include/migration/register.h'),
            'scope':'typed callbacks and real registration/pending/prepare/unregister, Ethernet padding and unused EEPROM type; not active migration or EEPROM emulation'}


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=Path)
    parser.add_argument('--expect-eeprom',choices=['0','1'],required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args();result=test(args.build.resolve(),args.expect_eeprom=='1')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    raise SystemExit(0 if result['passed'] else 1)
