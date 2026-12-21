#!/usr/bin/env python3
"""Run the upstream ptimer contract cases in isolated processes, with frozen inputs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import zipfile

ROOT=Path(__file__).resolve().parents[3]
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for n in ('build','dist','acceptance','inventory','output'):parser.add_argument('--'+n,type=Path,required=True)
    parser.add_argument('--reference',action='store_true')
    parser.add_argument('--trace',action='store_true')
    parser.add_argument('--host-timer',action='store_true',help='Trace with qtest/icount disabled')
    parser.add_argument('--range-trace',action='store_true')
    parser.add_argument('--safety',action='store_true',help='Owned overflow policy, without native oracle')
    parser.add_argument('--fault',choices=('none','rounding','fraction','transaction','host-limit','wide-precision'),default='none')
    parser.add_argument('--only',default='')
    args=parser.parse_args();base=args.build.resolve();dist=args.dist.resolve()
    if args.range_trace or args.safety:args.trace=True
    assert not args.safety or not (args.reference or args.range_trace or args.host_timer)
    assert not (args.range_trace and args.host_timer)
    assert not args.host_timer or args.trace
    accepted=json.loads(args.acceptance.read_text());inventory=json.loads(args.inventory.read_text())
    identities={n:sha(base/n) for n in ('qemu-system-arm.exe','lqemu-arm.dll')}
    assert accepted['passed'] and sha(args.inventory)==accepted['inventorySha256']
    assert identities=={'qemu-system-arm.exe':accepted['exeSha256'],'lqemu-arm.dll':accepted['dllSha256']}
    entries=json.loads((base/'compile_commands.json').read_text())
    fixture_row=next(e for e in entries if e['file'].replace('\\','/').endswith('/tests/unit/ptimer-test.c'))
    fixture=(Path(fixture_row['directory'])/fixture_row['file']).resolve()
    stubs=fixture.with_name('ptimer-test-stubs.c');header=fixture.with_name('ptimer-test.h')
    native=next(e for e in entries if 'tests/unit/ptimer-test.exe.p/' in e.get('output','').replace('\\','/') and e['file'].replace('\\','/').endswith('/hw/core/ptimer.c'))
    original=(Path(native['directory'])/native['file']).resolve()
    assert sha(original)==inventory['sources']['hw/core/ptimer.c']['sha256']
    source=original if args.reference else ROOT/'engine/cpu/tcg/ptimer_owned.c'
    trace=Path(__file__).with_name('ptimer-range-trace.c' if args.range_trace else 'ptimer-transaction-trace.c')
    if args.safety:trace=Path(__file__).with_name('ptimer-safety-test.c')
    main_source=trace if args.trace else fixture
    stdio=Path(__file__).with_name('ptimer-contract-stdio.c')
    owned_header=ROOT/'engine/cpu/tcg/ptimer_owned.h'
    frozen={p:p.read_bytes() for p in [fixture,stubs,header,trace,source,original,stdio,Path(__file__).resolve(),
        owned_header,original.parents[2]/'include/hw/ptimer.h',original.parents[2]/'include/hw/clock.h']}
    dist.mkdir(parents=True,exist_ok=False)
    if args.fault!='none':
        assert not args.reference
        edits={
            'rounding':('&& now!=s->last_event) ++count;','&& false) ++count;'),
            'fraction':('s->period=ns;s->period_frac=fraction;','s->period=ns;s->period_frac=0;'),
            'transaction':('if(s->enabled) {s->need_reload=true;}','if(s->enabled) {s->next_event=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);s->need_reload=true;}'),
            'host-limit':('if(owned_host_limited(s,s->delta))','if(false)'),
            'wide-precision':('owned_read_quotient(s->next_event-now,period)','((__uint128_t)(s->next_event-now)<<32)/period'),
        }
        old,new=edits[args.fault];text=source.read_text();assert old in text
        source=dist/'fault-ptimer.c';source.write_text(text.replace(old,new));frozen[source]=source.read_bytes()
    overlay=dist/'api/hw/ptimer.h';overlay.parent.mkdir(parents=True);overlay.write_bytes(frozen[owned_header])
    frozen[overlay]=overlay.read_bytes()
    compiled=[];commands=[]
    for index,path in enumerate((main_source,stubs,source,stdio)):
        row=native if index==2 else fixture_row
        command=list(row.get('arguments') or shlex.split(row['command']))
        if not args.reference:command[1:1]=['-iquote',str(dist/'api')]
        obj=dist/f'unit-{index}.obj'
        for flag,value in [('-c',str(path)),('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))]:
            if flag in command:command[command.index(flag)+1]=value
        subprocess.run(command,cwd=row['directory'],check=True);commands.append(command);compiled.append(obj)
    ninja=(base/'build.ninja').read_text()
    block=re.search(r'^build tests/unit/ptimer-test\.exe: [^\n]+\n((?: [^\n]*\n)*)',ninja,re.M)
    dependencies=shlex.split(block[0].splitlines()[0].split(': c_LINKER ',1)[1].split(' | ',1)[0])
    retained=[p for p in dependencies if 'tests/unit/ptimer-test.exe.p/' not in p]
    before={p:sha(base/p) for p in retained}
    flags=shlex.split(re.search(r'^ LINK_ARGS = (.+)$',block[1],re.M)[1])
    flags.insert(flags.index('-Wl,--end-group'),'-liconv')
    exe=dist/'ptimer-contract.exe';linkmap=dist/'ptimer.map'
    link=['cc','-m64',*[str(base/p) for p in retained],*[str(p) for p in compiled],*flags,'-Wl,-Map,'+str(linkmap),'-o',str(exe)]
    subprocess.run(link,cwd=base,check=True)
    listing=subprocess.run([str(exe),'-l'],capture_output=True,text=True,check=True) if not args.trace else None
    cases=['trace-matrix'] if args.trace else [line for line in re.findall(r'^#? ?(/ptimer/.*)$',listing.stdout,re.M) if args.only in line]
    assert cases, 'no contract cases matched'
    def execute(case):
        command=[str(exe)] if args.trace else [str(exe),'-p',case];timed=False
        environment=os.environ.copy()
        environment['LQ_PTIMER_HOST_TIMER']='1' if args.host_timer else '0'
        try:run=subprocess.run(command,capture_output=True,text=True,timeout=3,env=environment)
        except subprocess.TimeoutExpired as error:
            def decoded(v):return v.decode(errors='replace') if isinstance(v,bytes) else v or ''
            run=subprocess.CompletedProcess(command,-1,decoded(error.stdout),decoded(error.stderr));timed=True
        marker=bool(re.search(r'^PTIMER_RANGE_DONE cases=[1-9][0-9]*$',run.stdout,re.M)) if args.range_trace else 'PTIMER_TRACE_DONE cases=144' in run.stdout
        if args.safety:marker='PTIMER_SAFETY_DONE cases=8' in run.stdout
        passed=run.returncode==0 and not timed and (marker if args.trace else bool(re.search(r'^1\.\.1$',run.stdout,re.M)) and ('ok 1 '+case) in run.stdout)
        return dict(case=case,passed=passed,returncode=run.returncode,timedOut=timed,stdout=run.stdout,stderr=run.stderr)
    runs=[]
    with ThreadPoolExecutor(max_workers=8) as pool:
        for row in pool.map(execute,cases):
            runs.append(row)
            if len(runs)%96==0:print('contract cases completed:',len(runs),flush=True)
    for p,data in frozen.items():assert p.read_bytes()==data,p
    assert all(sha(base/p)==h for p,h in before.items())
    assert all(sha(base/p)==h for p,h in identities.items())
    snapshot=dist/'sources.zip'
    with zipfile.ZipFile(snapshot,'w',zipfile.ZIP_DEFLATED) as z:
        for i,(p,data) in enumerate(frozen.items()):z.writestr(str(i)+'/'+p.name,data)
    failures=[r for r in runs if not r['passed']]
    result=dict(passed=not failures,reference=args.reference,fault=args.fault,hostTimer=args.host_timer,rangeTrace=args.range_trace,safety=args.safety,traceMode=args.trace,traceEquivalenceNotChecked=args.trace and not args.safety,only=args.only,cases=len(cases),failed=len(failures),runs=runs,
                sourceBindings={str(p):hashlib.sha256(data).hexdigest() for p,data in frozen.items()},
                sourceSnapshot=str(snapshot),sourceSnapshotSha256=sha(snapshot),baseIdentity=identities,
                baseUnchanged=True,acceptedInventorySha256=sha(args.inventory),acceptanceSha256=sha(args.acceptance),
                retainedObjects=before,compileCommands=commands,linkCommand=link,executableSha256=sha(exe),
                linkMapSha256=sha(linkmap),compilerSha256=sha(Path(shutil.which('cc'))),
                scope='Upstream ptimer API contract tests with mock timer queue/time and VMState symbols. Isolated case processes and complete failures retained. Not real CPU/Core integration, native queue migration, performance or license approval.')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    print('ptimer contract:',len(cases),'cases,',len(failures),'failed',flush=True)
    for r in failures[:12]:print(r['case'],(r['stdout']+r['stderr'])[-500:],flush=True)
    return 1 if failures else 0


if __name__=='__main__':raise SystemExit(main())
