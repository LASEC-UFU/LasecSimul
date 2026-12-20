"""Construct an ARM core without the legacy STM32 board and execute real Thumb.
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
from test_owned_runner import ROOT, sha


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('build','dist','acceptance','inventory','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--control',choices=['normal','wrong-model','double-clock','keep-timer','keep-clock','open-gate','keep-bus'],default='normal')
    parser.add_argument('--retire-devices',action='store_true')
    args=parser.parse_args()
    retire=args.retire_devices or args.control in ('keep-timer','keep-clock','open-gate','keep-bus')
    base=args.build.resolve();dist=args.dist.resolve();own=ROOT/'engine/cpu/tcg'
    accepted=json.loads(args.acceptance.read_text())
    inventory=json.loads(args.inventory.read_text())
    identity={n:sha(base/n) for n in ('qemu-system-arm.exe','lqemu-arm.dll')}
    if not accepted['passed'] or sha(args.inventory)!=accepted['inventorySha256'] or any(identity[n]!=accepted[k] for n,k in [
            ('qemu-system-arm.exe','exeSha256'),('lqemu-arm.dll','dllSha256')]):
        raise ValueError('accepted producer differs')
    objects=shlex.split((base/'lqemu.rsp').read_text());before={p:sha(base/p) for p in objects}
    entries=json.loads((base/'compile_commands.json').read_text())
    entry=next(e for e in entries if e['file'].replace('\\','/').endswith('/target/arm/cpu.c'))
    native_sources={}
    for name in ('target/arm/cpu.c','hw/arm/armv7m.c','system/main.c'):
        record=inventory['sources'][name]
        if len(record['objects'])!=1 or objects.count(record['objects'][0])!=1:
            raise ValueError('native source must have one linked object: '+name)
        compile_row=next(e for e in entries if e.get('output','').replace('\\','/')==record['objects'][0])
        path=(Path(compile_row['directory'])/compile_row['file']).resolve()
        if sha(path)!=record['sha256']:
            raise ValueError('native source differs from accepted inventory: '+name)
        native_sources[name]=dict(sha256=sha(path),object=record['objects'][0])
    dist.mkdir(parents=True,exist_ok=False)
    source=own/'arm_core.c'
    if args.control!='normal':
        text=source.read_text()
        anchor,replacement={
            'wrong-model':('ARM_CPU_TYPE_NAME("cortex-m4")','ARM_CPU_TYPE_NAME("cortex-m3")'),
            'double-clock':('1000000000000.0 / cfg->clock_hz','2000000000000.0 / cfg->clock_hz'),
            'keep-timer':('ptimer_free(systick->ptimer);','/* Negative control: leave the live timer queued. */'),
            'keep-clock':('clock_clear_callback(system->dwt.cpuclk);','/* Negative control: retain the DWT callback. */'),
            'open-gate':('if (!lq_tcg_exit_gate_detach(&runner->exit_gate)) return -EBUSY;','/* Negative control: allow an open exit gate. */'),
            'keep-bus':('object_unparent(OBJECT(devices[i]));','/* Negative control: leave default-bus/reset roots. */'),
        }[args.control]
        if text.count(anchor)!=1:raise ValueError('control anchor not unique')
        source=dist/'core-control.c';source.write_text(text.replace(anchor,replacement,1))
    units=[Path(__file__).with_name('tcg-arm-core-test.c'),source]+[
        own/n for n in ['prepared_run.c','host_io.c','exit_gate.c','arm_run.c','arm_irq.c','arm_reset.c']]
    inputs={p:p.read_bytes() for p in units+[own/n for n in [
        'arm_core.h','prepared_run.h','host_io.h','exit_gate.h','arm_run.h','arm_irq.h','arm_reset.h']]+[Path(__file__)]}
    compiled=[];commands=[]
    for i,path in enumerate(units):
        obj=dist/f'unit-{i}.obj'
        command=list(entry.get('arguments') or shlex.split(entry['command']))
        command[1:1]=['-I'+str(ROOT/'engine/cpu/include'),'-I'+str(own)]
        for flag,value in [('-c',str(path)),('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))]:
            if flag in command:command[command.index(flag)+1]=value
        subprocess.run(command,cwd=entry['directory'],check=True);compiled.append(obj);commands.append(command)
    main_obj=[p for p in objects if p.endswith('system_main.c.obj')]
    if len(main_obj)!=1:raise ValueError('main not unique')
    objects[objects.index(main_obj[0])]=str(compiled[0]);objects += [str(p) for p in compiled[1:]]
    rsp=dist/'core.rsp';rsp.write_text(' '.join(shlex.quote(p) for p in objects))
    block=re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',(base/'build.ninja').read_text(),re.M)
    flags=shlex.split(re.search(r'^ LINK_ARGS = (.+)$',block[1],re.M)[1])
    link_map=dist/'core-test.map'
    exe=dist/'core-test.exe';link=['cc','-m64','@'+str(rsp),*flags,'-Wl,--wrap=tcg_cpu_exec',
                                 '-Wl,-Map,'+str(link_map),'-o',str(exe)]
    subprocess.run(link,cwd=base,check=True)
    if main_obj[0] in link_map.read_text():
        raise ValueError('native main still linked')
    for p in base.glob('*.dll'):shutil.copy2(p,dist/p.name)
    runs=[]
    for clock in ('legacy','rational'):
        command=[str(exe),'-M','lqemu-core-probe','-S','-nodefaults','-display','none',
                 '-monitor','none','-serial','null','-accel','tcg,thread=single',
                 '-icount','shift=0,align=off,sleep=off']
        run=subprocess.run(command,cwd=base,env=dict(os.environ,LASECSIMUL_LQEMU_CLOCK=clock,
                           LASECSIMUL_LQEMU_CORE_RETIRE=str(int(retire))),
                           capture_output=True,text=True,timeout=30)
        output=run.stdout+run.stderr
        marker=re.search(r'ARM core: checks=(\d+) constructed=1 legacy-board=0 rejected=5 guest=15 mmio=4 irq=1 reset=1 retained=1',output)
        fault={'wrong-model':'object_get_typename','double-clock':'now==origin+',
               'keep-timer':'qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL)<0',
               'keep-clock':'!system->dwt.cpuclk->callback',
               'open-gate':'lq_tcg_arm_core_quiesce_devices(core,&runner)==-EBUSY',
               'keep-bus':'!qdev_is_realized(devices[i]) && !devices[i]->parent_bus && !OBJECT(devices[i])->parent'}.get(args.control)
        retired='ARM core devices: registrations=4 retired=4 timer=cancelled clocks=3 irq=2 overlays=6 late=10000 cpu=retained' in output
        ok=(run.returncode==0 and bool(marker) and int(marker[1])>=77 and
            retired==retire) if args.control=='normal' else run.returncode!=0 and fault in output
        runs.append(dict(clock=clock,passed=ok,returncode=run.returncode,command=command,output=output,
                         checks=int(marker[1]) if marker else 0,devicesRetired=retired,expectedFault=fault))
        print(clock,args.control,'passed' if ok else 'FAILED',output[-1800:],flush=True)
    if any(p.read_bytes()!=b for p,b in inputs.items()):raise ValueError('source changed during test')
    for p,data in inputs.items():
        target=dist/'source-snapshot'/p.name;target.parent.mkdir(exist_ok=True);target.write_bytes(data)
    if any(sha(base/p)!=h for p,h in before.items()) or any(sha(base/p)!=h for p,h in identity.items()):
        raise ValueError('accepted producer changed')
    result=dict(passed=all(r['passed'] for r in runs),control=args.control,retireDevices=retire,runs=runs,commands=commands,
                linkCommand=link,sourceBindings={str(p):sha(p) for p in inputs},
                originalCoreSourceSha256=sha(own/'arm_core.c'),executableSha256=sha(exe),
                baseIdentity=identity,acceptanceSha256=sha(args.acceptance),inventorySha256=sha(args.inventory),
                nativeSources=native_sources,removedMain=main_obj[0],linkMapSha256=sha(link_map),
                baseObjectsSha256=hashlib.sha256(json.dumps(before,sort_keys=True).encode()).hexdigest(),
                scope='Bootstrap a private ARMv7M core and address space without instantiating legacy STM32. '
                      'Real Thumb/MMIO timestamps/IRQ/WFI/power reset, invalid configuration preflight and fresh discard. '
                      'Optional core-device producer quiescence with pending timer, clock/IRQ/MMIO and registration removal. '
                      'CPU/address-space/TCG/RCU graph and partially failed realization intentionally retained: no complete destroy/rollback, '
                      'public CPU table, Core integration, descriptor MCU, licensing exclusion or speed acceptance.')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    return 0 if result['passed'] else 1


if __name__=='__main__':raise SystemExit(main())
