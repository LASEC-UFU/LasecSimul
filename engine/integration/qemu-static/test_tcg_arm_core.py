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
    parser.add_argument('--control',choices=['normal','wrong-model','double-clock','keep-timer','keep-clock','open-gate','keep-bus',
                                           'as-keep-listener','as-skip-commit','as-early-completion',
                                           'fiber-skip-stop'],default='normal')
    parser.add_argument('--retire-devices',action='store_true')
    parser.add_argument('--retire-address-spaces',action='store_true')
    parser.add_argument('--owner-fiber',action='store_true')
    args=parser.parse_args()
    args.owner_fiber=args.owner_fiber or args.control.startswith('fiber-')
    retire_as=args.owner_fiber or args.retire_address_spaces or args.control.startswith('as-')
    retire=retire_as or args.retire_devices or args.control in ('keep-timer','keep-clock','open-gate','keep-bus')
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
    native_paths={}
    for name in ('target/arm/cpu.c','hw/arm/armv7m.c','system/main.c','system/physmem.c'):
        record=inventory['sources'][name]
        if len(record['objects'])!=1 or objects.count(record['objects'][0])!=1:
            raise ValueError('native source must have one linked object: '+name)
        compile_row=next(e for e in entries if e.get('output','').replace('\\','/')==record['objects'][0])
        path=(Path(compile_row['directory'])/compile_row['file']).resolve()
        if sha(path)!=record['sha256']:
            raise ValueError('native source differs from accepted inventory: '+name)
        native_sources[name]=dict(sha256=sha(path),object=record['objects'][0])
        native_paths[name]=path
    dist.mkdir(parents=True,exist_ok=False)
    source=own/'arm_core.c'
    if args.control!='normal' and not args.control.startswith(('as-','fiber-')):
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
    as_glue=own/'arm_address_space.inc'
    if args.control.startswith('as-'):
        anchor,replacement={
            'as-keep-listener':('memory_listener_unregister(&slot->tcg_as_listener);','/* Deliberately retain listener. */'),
            'as-skip-commit':('process_queued_cpu_work(cpu);','/* Deliberately retain queued slot access. */'),
            'as-early-completion':('call_rcu(receipt, lq_tcg_as_complete, rcu);','lq_tcg_as_complete(receipt);'),
        }[args.control]
        text=as_glue.read_text()
        if text.count(anchor)!=1:raise ValueError('AS control anchor not unique')
        as_glue=dist/'as-control.inc';as_glue.write_text(text.replace(anchor,replacement,1))
    native_unit=dist/'physmem-composed.c'
    native_unit.write_text('#include "'+native_paths['system/physmem.c'].as_posix()+'"\n'
                           '#include "'+as_glue.as_posix()+'"\n')
    fixture=Path(__file__).with_name('tcg-arm-core-test.c')
    if args.control=='fiber-skip-stop':
        text=fixture.read_text();anchor='lqemu_inproc_vcpu_prepare_stop();'
        if text.count(anchor)!=1:raise ValueError('fiber stop anchor not unique')
        fixture=dist/'fixture-control.c';fixture.write_text(text.replace(anchor,'/* Deliberately omit cooperative stop. */',1))
    units=[fixture,source]+[
        own/n for n in ['prepared_run.c','host_io.c','exit_gate.c','arm_run.c','arm_irq.c','arm_reset.c']]+[native_unit]
    inputs={p:p.read_bytes() for p in units+[own/n for n in [
        'arm_core.h','prepared_run.h','host_io.h','exit_gate.h','arm_run.h','arm_irq.h','arm_reset.h',
        'arm_address_space.h']]+[Path(__file__),as_glue,*native_paths.values()]}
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
    old_physmem=native_sources['system/physmem.c']['object']
    objects[objects.index(main_obj[0])]=str(compiled[0])
    objects[objects.index(old_physmem)]=str(compiled[-1])
    objects += [str(p) for p in compiled[1:-1]]
    rsp=dist/'core.rsp';rsp.write_text(' '.join(shlex.quote(p) for p in objects))
    block=re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',(base/'build.ninja').read_text(),re.M)
    flags=shlex.split(re.search(r'^ LINK_ARGS = (.+)$',block[1],re.M)[1])
    link_map=dist/'core-test.map'
    exe=dist/'core-test.exe';link=['cc','-m64','@'+str(rsp),*flags,'-Wl,--wrap=tcg_cpu_exec',
                                 '-Wl,--wrap=g_free','-Wl,--wrap=rcu_unregister_thread',
                                 '-Wl,-Map,'+str(link_map),'-o',str(exe)]
    subprocess.run(link,cwd=base,check=True)
    if any(obj in link_map.read_text() for obj in (main_obj[0],old_physmem)):
        raise ValueError('replaced native object still linked')
    for p in base.glob('*.dll'):shutil.copy2(p,dist/p.name)
    runs=[]
    for clock in ('legacy','rational'):
        command=[str(exe),'-M','lqemu-core-probe','-S','-nodefaults','-display','none',
                 '-monitor','none','-serial','null','-accel','tcg,thread=single',
                 '-icount','shift=0,align=off,sleep=off']
        run=subprocess.run(command,cwd=base,env=dict(os.environ,LASECSIMUL_LQEMU_CLOCK=clock,
                           LASECSIMUL_LQEMU_CORE_RETIRE=str(int(retire)),
                           LASECSIMUL_LQEMU_CORE_RETIRE_AS=str(int(retire_as)),
                           LASECSIMUL_LQEMU_CORE_OWNER_FIBER=str(int(args.owner_fiber))),
                           capture_output=True,text=True,timeout=30)
        output=run.stdout+run.stderr
        marker=re.search(r'ARM core: checks=(\d+) constructed=1 legacy-board=0 rejected=5 guest=15 mmio=4 irq=1 reset=1 retained=1',output)
        fault={'wrong-model':'object_get_typename','double-clock':'now==origin+',
               'keep-timer':'qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL)<0',
               'keep-clock':'!system->dwt.cpuclk->callback',
               'open-gate':'lq_tcg_arm_core_quiesce_devices(core,&runner)==-EBUSY',
               'keep-bus':'!qdev_is_realized(devices[i]) && !devices[i]->parent_bus && !OBJECT(devices[i])->parent',
               'as-keep-listener':'!slot->tcg_as_listener.address_space',
               'as-skip-commit':'cpu_work_list_empty(cpu)',
               'as-early-completion':'!lq_tcg_arm_core_address_spaces_reclaimed(core)',
               'fiber-skip-stop':'fiber_returned && lqemu_inproc_vcpu_exited() && !current_cpu && !bql_locked()'}.get(args.control)
        retired='ARM core devices: registrations=4 retired=4 timer=cancelled clocks=3 irq=2 overlays=6 late=10000 cpu=retained' in output
        as_retired='ARM core AS: spaces=1 slotsFreed=1 storageFreed=1 heldReader=1 reclaimed=1 cpu=retained' in output
        fiber_exited='ARM core owner: fiberReturned=1 rcuDetached=1 separateIo=1 ioJoined=1 cpu=retained' in output
        ok=(run.returncode==0 and bool(marker) and int(marker[1])>=77 and
            retired==retire and as_retired==retire_as and fiber_exited==args.owner_fiber) if args.control=='normal' else run.returncode!=0 and fault in output
        runs.append(dict(clock=clock,passed=ok,returncode=run.returncode,command=command,output=output,
                         checks=int(marker[1]) if marker else 0,devicesRetired=retired,addressSpacesRetired=as_retired,
                         ownerFiberExited=fiber_exited,expectedFault=fault))
        print(clock,args.control,'passed' if ok else 'FAILED',output[-1800:],flush=True)
    if any(p.read_bytes()!=b for p,b in inputs.items()):raise ValueError('source changed during test')
    for p,data in inputs.items():
        target=dist/'source-snapshot'/p.name;target.parent.mkdir(exist_ok=True);target.write_bytes(data)
    if any(sha(base/p)!=h for p,h in before.items()) or any(sha(base/p)!=h for p,h in identity.items()):
        raise ValueError('accepted producer changed')
    result=dict(passed=all(r['passed'] for r in runs),control=args.control,retireDevices=retire,
                retireAddressSpaces=retire_as,ownerFiber=args.owner_fiber,runs=runs,commands=commands,
                linkCommand=link,sourceBindings={str(p):sha(p) for p in inputs},
                originalCoreSourceSha256=sha(own/'arm_core.c'),executableSha256=sha(exe),
                baseIdentity=identity,acceptanceSha256=sha(args.acceptance),inventorySha256=sha(args.inventory),
                nativeSources=native_sources,removedMain=main_obj[0],replacedPhysmem=old_physmem,linkMapSha256=sha(link_map),
                baseObjectsSha256=hashlib.sha256(json.dumps(before,sort_keys=True).encode()).hexdigest(),
                scope='Bootstrap a private ARMv7M core and address space without instantiating legacy STM32. '
                      'Real Thumb/MMIO timestamps/IRQ/WFI/power reset, invalid configuration preflight and fresh discard. '
                      'Optional core-device producer quiescence with pending timer, clock/IRQ/MMIO and registration removal. '
                      'Optional private CPU AS retirement and receipt after native AS/storage callbacks; held RCU reader and observed native frees. '
                      'CPU/TCG/backing and nested FlatView callbacks plus partially failed realization remain outside complete destroy/rollback, '
                      'public CPU table, Core integration, descriptor MCU, licensing exclusion or speed acceptance.')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    return 0 if result['passed'] else 1


if __name__=='__main__':raise SystemExit(main())
