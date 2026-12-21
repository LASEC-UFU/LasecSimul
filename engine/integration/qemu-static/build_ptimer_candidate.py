#!/usr/bin/env python3
"""Build a complete experimental producer from a frozen, separately staged tree.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('source','build','accepted-build','manifest','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--resume',action='store_true',help='Reuse a terminal failed build; preserve earlier logs')
    parser.add_argument('--producer',type=Path,help='Fresh output directory for the EXE/DLL pair')
    args=parser.parse_args();source=args.source.resolve();build=args.build.resolve()
    os.environ['PYTHONDONTWRITEBYTECODE']='1'
    accepted=args.accepted_build.resolve()
    assert build!=accepted and source!=accepted
    before=json.loads(args.manifest.read_text())
    def validate():
        actual={p.relative_to(source).as_posix():sha(p) for p in source.rglob('*') if p.is_file()}
        return actual==before
    assert validate(),'candidate source differs before build'
    baseline={p:sha(accepted/p) for p in ('qemu-system-arm.exe','lqemu-arm.dll')}
    if args.resume:assert (build/'build.ninja').is_file()
    else:build.mkdir(parents=True,exist_ok=False)
    producer=args.producer.resolve() if args.producer else build
    if args.producer:producer.mkdir(parents=True,exist_ok=False)
    config=(accepted/'config.log').read_text().splitlines()[1]
    options=shlex.split(config.split('Configured with: ',1)[1])[1:]
    bash=shutil.which('bash');assert bash
    commands=[];logs=[];failure=None
    try:
        steps=(
            ('configure',[bash,str(source/'configure'),*options]),
            ('build',['ninja','-j8','qemu-system-arm.exe']))
        if args.resume:steps=steps[1:]
        for name,command in steps:
            commands.append(command);log=build/(args.output.stem+'-'+name+'.log');assert not log.exists();logs.append(log)
            print('Starting '+name,flush=True)
            with log.open('wb') as out:subprocess.run(command,cwd=build,stdout=out,stderr=subprocess.STDOUT,check=True)
        ninja=(build/'build.ninja').read_text()
        block=re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',ninja,re.M)
        dependency_text=re.split(r': c_LINKER(?:_RSP)? ',block[0].splitlines()[0],maxsplit=1)[1]
        dependencies=shlex.split(dependency_text.split(' | ',1)[0])
        main=[p for p in dependencies if p.endswith('system_main.c.obj')]
        assert len(main)==1,main
        # system/main.c also owns qemu_default_main and qemu_main; the accepted
        # producer retains this unit in the DLL alongside its export unit.
        objects=list(dependencies)
        entries=json.loads((build/'compile_commands.json').read_text())
        entry=next(e for e in entries if e.get('output','').replace('\\','/')==main[0])
        command=list(entry.get('arguments') or shlex.split(entry['command']))
        extra=build/(args.output.stem+'-exports.obj');dep=Path(str(extra)+'.d')
        assert not extra.exists()
        for flag,value in (('-c',str(source/'system/lqemu-dll.c')),('-o',str(extra)),('-MF',str(dep)),('-MQ',str(extra))):
            if flag in command:command[command.index(flag)+1]=value
        commands.append(command);log=build/(args.output.stem+'-exports.log');assert not log.exists();logs.append(log)
        with log.open('wb') as out:subprocess.run(command,cwd=build,stdout=out,stderr=subprocess.STDOUT,check=True)
        objects.append(extra.name)
        flags=shlex.split(re.search(r'^ LINK_ARGS = (.+)$',block[1],re.M)[1])
        response=producer/'ptimer-dll.rsp';response.write_text(' '.join(shlex.quote(p) for p in objects))
        command=['cc','-m64','-shared','@'+str(response),*flags,
            '-Wl,-Map,'+str(producer/'ptimer-dll.map'),'-o',str(producer/'lqemu-arm.dll')]
        commands.append(command);log=build/(args.output.stem+'-dll.log');assert not log.exists();logs.append(log)
        with log.open('wb') as out:subprocess.run(command,cwd=build,stdout=out,stderr=subprocess.STDOUT,check=True)
        for path in accepted.glob('*.dll'):
            if path.name!='lqemu-arm.dll':shutil.copy2(path,producer/path.name)
        if producer!=build:shutil.copy2(build/'qemu-system-arm.exe',producer/'qemu-system-arm.exe')
        print('Complete candidate EXE and DLL built',flush=True)
    except (subprocess.CalledProcessError,AssertionError,IndexError) as error:
        failure=str(error);print(failure,flush=True)
    source_unchanged=validate()
    if not source_unchanged:failure=(failure or '')+'; candidate source changed after freeze'
    assert all(sha(accepted/p)==digest for p,digest in baseline.items())
    result=dict(passed=failure is None,failure=failure,sourceManifest=str(args.manifest.resolve()),
        sourceManifestSha256=sha(args.manifest),sourceUnchanged=source_unchanged,baseUnchanged=True,
        baseIdentity=baseline,commands=commands,logs={str(p):sha(p) for p in logs},
        source=str(source),build=str(build),producer=str(producer),driverSha256=sha(Path(__file__)),
        scope='Full experimental MCU producer build only; runtime, speed and license acceptance separate')
    if failure is None:
        result.update(exeSha256=sha(producer/'qemu-system-arm.exe'),dllSha256=sha(producer/'lqemu-arm.dll'),
                      linkMapSha256=sha(producer/'ptimer-dll.map'))
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    return int(failure is not None)

if __name__=='__main__':
    raise SystemExit(main())
