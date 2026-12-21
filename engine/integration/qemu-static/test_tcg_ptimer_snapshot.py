#!/usr/bin/env python3
"""Native bound-ptimer capture/rebase; isolated fresh artifacts, immutable base.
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
import zipfile

ROOT = Path(__file__).resolve().parents[3]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('build', 'dist', 'acceptance', 'inventory', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--control', choices=['normal', 'skip-fields', 'early-mutate', 'skip-phase', 'skip-notify'], default='normal')
    args = parser.parse_args()
    base, dist = args.build.resolve(), args.dist.resolve()
    own = ROOT / 'engine/cpu/tcg'
    fixture = Path(__file__).with_name('tcg-ptimer-snapshot-test.c')
    inputs = [Path(__file__).resolve(), fixture, own/'ptimer_core.h', own/'ptimer_core.inc',
              own/'ptimer_snapshot.h', own/'ptimer_snapshot.inc', ROOT/'engine/core/src/events.c',
              ROOT/'engine/core/include/lqemu/events.h', ROOT/'engine/core/include/lqemu/time.h',
              args.acceptance.resolve(), args.inventory.resolve()]
    frozen = {str(p): p.read_bytes() for p in inputs}
    accepted = json.loads(frozen[str(args.acceptance.resolve())])
    inventory = json.loads(frozen[str(args.inventory.resolve())])
    identity = {n: sha(base/n) for n in ('qemu-system-arm.exe', 'lqemu-arm.dll')}
    if not accepted['passed'] or sha(args.inventory) != accepted['inventorySha256'] or any(
            identity[n] != accepted[k] for n,k in [('qemu-system-arm.exe','exeSha256'), ('lqemu-arm.dll','dllSha256')]):
        raise ValueError('accepted producer/inventory differs')
    objects = shlex.split((base/'lqemu.rsp').read_text())
    before = {o: sha(base/o) for o in objects}
    record = inventory['sources']['hw/core/ptimer.c']
    if len(record['objects']) != 1 or objects.count(record['objects'][0]) != 1:
        raise ValueError('native ptimer object must be unique')
    entries = json.loads((base/'compile_commands.json').read_text())
    native = next(e for e in entries if e.get('output','').replace('\\','/') == record['objects'][0])
    original = (Path(native['directory'])/native['file']).resolve()
    if sha(original) != record['sha256']:
        raise ValueError('native ptimer source differs from accepted inventory')
    frozen[str(original)] = original.read_bytes()
    dist.mkdir(parents=True, exist_ok=False)
    glue = own/'ptimer_snapshot.inc'
    fault = None
    if args.control != 'normal':
        text = glue.read_text(encoding='utf8')
        anchor, replacement, fault = {
            'skip-fields': ('timer->limit = s.limit;', '/* deliberately retain old limit */', 'actual.limit==saved.limit'),
            'early-mutate': ('status = snapshot_values(&s, r->timer->policy_mask);', 'r->timer->limit ^= 1;\n    status = snapshot_values(&s, r->timer->policy_mask);', '!memcmp(&native_before,&native_after'),
            'skip-phase': ('if (!status && expected != actual) status = -EXDEV;', '/* deliberately ignore phase witness */', '==expected'),
            'skip-notify': ('if (target.changed) target.changed(target.opaque);', '/* deliberately omit notification */', 'changes==notifications+1'),
        }[args.control]
        count = text.count(anchor)
        if count != (2 if args.control == 'skip-phase' else 1):
            raise ValueError('control anchor count differs')
        glue = dist/'snapshot-control.inc'
        glue.write_text(text.replace(anchor,replacement),encoding='utf8')
    includes = ['qemu/osdep.h','hw/ptimer.h','migration/vmstate.h','qemu/host-utils.h',
                'exec/replay-core.h','sysemu/cpu-timers.h','sysemu/qtest.h','block/aio.h',
                'hw/clock.h','qemu/main-loop.h','ptimer_core.h']
    prefix = ''.join('#include "'+h+'"\n' for h in includes)
    prefix += 'static int64_t lq_ptimer_core_clock(ptimer_state *, QEMUClockType);\n'
    prefix += 'static void lq_ptimer_core_mod(ptimer_state *, int64_t);\n'
    prefix += 'static void lq_ptimer_core_del(ptimer_state *);\nstatic void lq_ptimer_core_free(ptimer_state *);\n'
    macros = {'qemu_clock_get_ns(id)':'lq_ptimer_core_clock(s,id)',
              'timer_mod(timer,expires)':'lq_ptimer_core_mod(s,expires)', 'timer_del(timer)':'lq_ptimer_core_del(s)',
              'timer_free(timer)':'lq_ptimer_core_free(s)', 'vmstate_ptimer':'lq_retained_vmstate_ptimer'}
    prefix += ''.join('#define '+k+' '+v+'\n' for k,v in macros.items())
    prefix += '#include "'+original.as_posix()+'"\n'
    prefix += ''.join('#undef '+k.split('(')[0]+'\n' for k in macros)
    component = dist/'ptimer-composed.c'
    component.write_text(prefix+'#include "'+(own/'ptimer_core.inc').as_posix()+'"\n#include "'+glue.as_posix()+'"\n',encoding='utf8')
    generated = {str(p):p.read_bytes() for p in {component,glue} if p.parent==dist}
    cpu_entry = next(e for e in entries if e['file'].replace('\\','/').endswith('/target/arm/cpu.c'))
    compiled, commands = [], []
    for source, entry, name in [(fixture,cpu_entry,'probe'), (component,native,'ptimer'), (ROOT/'engine/core/src/events.c',cpu_entry,'events')]:
        obj = dist/(name+'.obj')
        command = list(entry.get('arguments') or shlex.split(entry['command']))
        command[1:1] = ['-I'+str(ROOT/'engine/core/include'),'-I'+str(own)]
        for flag,value in [('-c',str(source)),('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))]:
            if flag not in command:
                raise ValueError('compile flag absent: '+flag)
            command[command.index(flag)+1] = value
        subprocess.run(command,cwd=entry['directory'],check=True)
        compiled.append(obj);commands.append(command)
    main_objects = [o for o in objects if o.endswith('system_main.c.obj')]
    if len(main_objects)!=1:
        raise ValueError('main object must be unique')
    objects[objects.index(main_objects[0])] = str(compiled[0])
    objects[objects.index(record['objects'][0])] = str(compiled[1]);objects.append(str(compiled[2]))
    rsp = dist/'test.rsp';rsp.write_text(' '.join(shlex.quote(o) for o in objects))
    target = re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',(base/'build.ninja').read_text(),re.M)
    flags = re.search(r'^ LINK_ARGS = (.+)$',target[1],re.M)[1]
    exe = dist/'ptimer-snapshot.exe';linkmap=dist/'test.map'
    link = ['cc','-m64','@'+str(rsp),*shlex.split(flags),'-Wl,--wrap=tcg_cpu_exec',
            '-Wl,--wrap=cpus_get_virtual_clock','-Wl,-Map,'+str(linkmap),'-o',str(exe)]
    subprocess.run(link,cwd=base,check=True)
    if record['objects'][0] in linkmap.read_text(errors='replace'):
        raise ValueError('retained ptimer object survived replacement')
    runs=[]
    for clock in ('legacy','rational'):
        command=[str(exe),'-M','none','-S','-nodefaults','-display','none','-monitor','none','-serial','null',
                 '-accel','tcg,thread=single','-icount','shift=0,align=off,sleep=off']
        timed_out=False
        try:
            run=subprocess.run(command,cwd=base,capture_output=True,text=True,timeout=30,
                               env=dict(os.environ,LASECSIMUL_LQEMU_CLOCK=clock))
        except subprocess.TimeoutExpired as error:
            def decoded(v):return v.decode(errors='replace') if isinstance(v,bytes) else v or ''
            run=subprocess.CompletedProcess(command,-1,decoded(error.stdout),decoded(error.stderr));timed_out=True
        output=run.stdout+run.stderr;print(clock,output[:10000],flush=True)
        marker=re.search(r'TCG ptimer snapshot: checks=(\d+) scenarios=4',output)
        rows=re.findall(r'snapshot scenario=(\d) phase=375 shift=20375 ties=ABTC callbacks=(\d)',output)
        passed=run.returncode==0 and bool(marker) and rows==[('0','3'),('1','2'),('2','3'),('3','3')]
        runs.append(dict(clock=clock,command=command,returncode=run.returncode,timedOut=timed_out,
                         stdout=run.stdout,stderr=run.stderr,passed=passed,checks=int(marker[1]) if marker else 0,
                         expectedFaultDetected=bool(not timed_out and fault and fault in output)))
    if any(p.read_bytes()!=data for p,data in [(Path(k),v) for k,v in (frozen|generated).items()]):
        raise ValueError('source changed during build/run')
    if any(sha(base/o)!=digest for o,digest in before.items()) or any(sha(base/n)!=digest for n,digest in identity.items()):
        raise ValueError('accepted base changed')
    snapshot=dist/'sources.zip'
    with zipfile.ZipFile(snapshot,'w',zipfile.ZIP_DEFLATED) as archive:
        for n,(name,data) in enumerate((frozen|generated).items()):archive.writestr(str(n)+'/'+Path(name).name,data)
    result=dict(passed=all(r['passed'] for r in runs),control=args.control,runs=runs,
                expectedFault=fault,expectedFaultDetected=all(r['expectedFaultDetected'] for r in runs),
                inputs={k:hashlib.sha256(v).hexdigest() for k,v in frozen.items()},
                generated={k:hashlib.sha256(v).hexdigest() for k,v in generated.items()},
                sourceSnapshot=str(snapshot),sourceSnapshotSha256=sha(snapshot),
                compilerSha256=sha(Path(shutil.which('cc'))),compileCommands=commands,linkCommand=link,
                executableSha256=sha(exe),linkMapSha256=sha(linkmap),
                originalObject=record['objects'][0],originalObjectSha256=before[record['objects'][0]],
                originalObjectReplaced=True,acceptedBaseUnchanged=True,baseIdentity=identity,
                runtimeObjectsSha256=hashlib.sha256(json.dumps(before,sort_keys=True).encode()).hexdigest(),
                fixtureObjects={p.name:sha(p) for p in compiled},
                scope='Owned numeric bound-ptimer component restore with fractional Core mapping; no CPU execution, aggregate load, full queue restore or speed acceptance.')
    args.output.write_text(json.dumps(result,indent=2)+'\n',encoding='utf8')
    raise SystemExit(0 if result['passed'] else 1)


if __name__=='__main__':main()
