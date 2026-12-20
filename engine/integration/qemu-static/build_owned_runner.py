"""Link an isolated experimental DLL with the Core-owned ARM runner enabled by opt-in.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shlex
import shutil
import subprocess

ROOT=Path(__file__).resolve().parents[3]
sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()

def build(args):
    base=args.build.resolve();dist=args.dist.resolve();own=ROOT/'engine/cpu/tcg'
    own_files=[own/name for name in ['prepared_run.c','prepared_run.h','host_io.c','host_io.h','arm_run.c','arm_run.h',
        'arm_events.c','arm_events.h','event_budget.h','arm_systick.c','arm_systick.h','module_runner.c','module_runner.h',
        'ptimer_core.inc','ptimer_core.h','clock_capture.inc','clock_capture.h','clock_idle.inc','clock_idle.h',
        'systick_owner_prelude.inc','systick_owner.inc','exit_gate.c','exit_gate.h']]
    own_files += [ROOT/'engine/core/src/events.c',ROOT/'engine/core/include/lqemu/events.h',ROOT/'engine/core/include/lqemu/time.h',ROOT/'engine/cpu/include/lqemu/cpu.h']
    own_files.append(Path(__file__).with_name('owned-stop-exports.inc').resolve())
    if args.gate_probe: own_files.append(Path(__file__).with_name('module-exit-gate-probe.inc').resolve())
    if args.pc_sample: own_files.append(Path(__file__).with_name('module-pc-sampler.inc').resolve())
    if args.pc_sample and args.gate_probe:raise ValueError('diagnostic compositions must be separate')
    own_inputs={p:p.read_bytes() for p in own_files+[Path(__file__).resolve()]}
    accepted=json.loads(args.acceptance.read_text());inventory=json.loads(args.inventory.read_text())
    identity={name:sha(base/name) for name in ['qemu-system-arm.exe','lqemu-arm.dll']}
    if not accepted['passed'] or sha(args.inventory)!=accepted['inventorySha256'] or any(
            identity[n]!=accepted[k] for n,k in [('qemu-system-arm.exe','exeSha256'),('lqemu-arm.dll','dllSha256')]):
        raise ValueError('accepted producer differs')
    objects=shlex.split((base/'lqemu.rsp').read_text());fingerprint={p:sha(base/p) for p in objects}
    entries=json.loads((base/'compile_commands.json').read_text())
    cpu_entry=next(e for e in entries if e['file'].replace('\\','/').endswith('/target/arm/cpu.c'))
    dist.mkdir(parents=True,exist_ok=False)
    commands=[];replaced=[];compiled=[];sources={}

    def native(name,direct=True):
        row=inventory['sources'][name]
        if len(row['objects'])!=1 or objects.count(row['objects'][0])!=(1 if direct else 0):raise ValueError('non-unique native object: '+name)
        if name=='system/lqemu-dll.c':
            # The accepted mkdll producer compiles this extra unit with the
            # system/main.c options; it is not a Ninja compile_commands row.
            entry=next(e for e in entries if e['file'].replace('\\','/').endswith('/system/main.c'))
            path=(Path(entry['directory'])/entry['file']).resolve().with_name('lqemu-dll.c')
        else:
            entry=next(e for e in entries if e.get('output','').replace('\\','/')==row['objects'][0])
            path=(Path(entry['directory'])/entry['file']).resolve()
        if sha(path)!=row['sha256']:raise ValueError('native source differs: '+name)
        return row['objects'][0],entry,path

    def compile_file(path,entry,label,extra=None):
        obj=dist/(label+'.obj');command=list(entry.get('arguments') or shlex.split(entry['command']))
        command[1:1]=['-I'+str(ROOT/'engine/core/include'),'-I'+str(own),*(['-flto'] if args.lto else []),*(extra or [])]
        for flag,value in [('-c',str(path)),('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))]:
            if flag in command:command[command.index(flag)+1]=value
        if args.owned_o3 and (path.is_relative_to(own) or path == ROOT/'engine/core/src/events.c' or path.name.startswith('module-runner-')):
            command += ['-O3', '-fno-semantic-interposition']
        subprocess.run(command,cwd=entry['directory'],check=True)
        commands.append(command);compiled.append(obj);sources[str(path)]=sha(path)
        return str(obj)

    old,entry,path=native('system/lqemu-dll.c')
    text=path.read_text()
    before='LQEMU_EXPORT unsigned lqemu_stop_protocol(void)\n{\n    return lqemu_inproc_negotiate_stop_protocol();\n}'
    if text.count(before)!=1:raise ValueError('DLL stop protocol anchor not unique')
    text=text.replace(before,'',1)+'\n#include "'+Path(__file__).with_name('owned-stop-exports.inc').resolve().as_posix()+'"\n'
    unit=dist/'dll-native.c';unit.write_text(text)
    objects[objects.index(old)]=compile_file(unit,entry,'dll-native',['-I'+str(path.parent)]);replaced.append(old)

    old,entry,path=native('hw/core/ptimer.c')
    headers=['qemu/osdep.h','hw/ptimer.h','migration/vmstate.h','qemu/host-utils.h','exec/replay-core.h',
             'sysemu/cpu-timers.h','sysemu/qtest.h','block/aio.h','hw/clock.h','qemu/main-loop.h','ptimer_core.h']
    text=''.join('#include "'+h+'"\n' for h in headers)
    text+='static int64_t lq_ptimer_core_clock(ptimer_state *, QEMUClockType);\n'
    text+='static void lq_ptimer_core_mod(ptimer_state *, int64_t);\nstatic void lq_ptimer_core_del(ptimer_state *);\nstatic void lq_ptimer_core_free(ptimer_state *);\n'
    macros={'qemu_clock_get_ns(id)':'lq_ptimer_core_clock(s,id)','timer_mod(timer,expires)':'lq_ptimer_core_mod(s,expires)',
            'timer_del(timer)':'lq_ptimer_core_del(s)','timer_free(timer)':'lq_ptimer_core_free(s)','vmstate_ptimer':'lq_retained_vmstate_ptimer'}
    text+=''.join('#define '+k+' '+v+'\n' for k,v in macros.items())+'#include "'+path.as_posix()+'"\n'
    text+=''.join('#undef '+k.split('(')[0]+'\n' for k in macros)+'#include "'+(own/'ptimer_core.inc').as_posix()+'"\n'
    unit=dist/'ptimer-native.c';unit.write_text(text);objects[objects.index(old)]=compile_file(unit,entry,'ptimer');replaced.append(old)

    old,entry,path=native('accel/tcg/icount-common.c')
    unit=dist/'clock-native.c'
    unit.write_text('#include "qemu/osdep.h"\n#include "sysemu/cpu-timers.h"\nvoid lq_retained_start_warp_timer(void);\n'
        '#define icount_start_warp_timer lq_retained_start_warp_timer\n#include "'+path.as_posix()+'"\n'
        '#undef icount_start_warp_timer\n#include "'+(own/'clock_capture.inc').as_posix()+'"\n#include "'+(own/'clock_idle.inc').as_posix()+'"\n')
    objects[objects.index(old)]=compile_file(unit,entry,'clock');replaced.append(old)

    old,entry,path=native('accel/tcg/tcg-accel-ops-rr.c')
    text=path.read_text()
    edits=[('#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "module_runner.h"'),
           ('r = tcg_cpu_exec(cpu);','r = lq_tcg_module_exec(cpu);'),
           ('icount_process_data(cpu);','if (!lq_tcg_module_process_data(cpu)) icount_process_data(cpu);'),
           ('        if (qatomic_read(&rr_fiber_exit_requested)) return;\n        rr_stop_kick_timer();',
            '        if (qatomic_read(&rr_fiber_exit_requested)) return;\n        if (lq_tcg_module_idle()) break;\n        rr_stop_kick_timer();'),
           ('fiber_done:\n    assert(lqemu_inproc_fiber_mode());\n    rr_stop_kick_timer();',
            'fiber_done:\n    assert(lqemu_inproc_fiber_mode());\n    rr_stop_kick_timer();\n    while (!lq_tcg_module_stop()) rr_fiber_yield();')]
    for before,after in edits:
        if text.count(before)!=1:raise ValueError('RR integration anchor not unique: '+before)
        text=text.replace(before,after,1)
    unit=dist/'rr-native.c';unit.write_text(text)
    objects[objects.index(old)]=compile_file(unit,entry,'rr',['-I'+str(path.parent)]);replaced.append(old)

    old,entry,path=native('util/qemu-timer.c',direct=False)
    archive_timer=old;archive_timer_sha=sha(base/old)
    text=path.read_text()
    edits_timer=[('#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "module_runner.h"'),
        ('static void timerlist_rearm(QEMUTimerList *timer_list)\n{',
         'static void timerlist_rearm(QEMUTimerList *timer_list)\n{\n    if (lq_tcg_module_timer_rearm(timer_list == main_loop_tlg.tl[QEMU_CLOCK_VIRTUAL], qatomic_read(&timer_list->running))) return;'),
        ('bool timerlist_run_timers(QEMUTimerList *timer_list)\n{',
         'bool timerlist_run_timers(QEMUTimerList *timer_list)\n{\n    if (!lq_tcg_module_timer_allowed(timer_list->clock->type == QEMU_CLOCK_VIRTUAL)) return false;'),
        ('        ts->expire_time = -1;\n        cb = ts->cb;',
         '        int64_t owned_expiry = ts->expire_time;\n        ts->expire_time = -1;\n        cb = ts->cb;'),
        ('        cb(opaque);\n        qemu_mutex_lock(&timer_list->active_timers_lock);',
         '        lq_tcg_module_before_timer(owned_expiry, timer_list->clock->type == QEMU_CLOCK_VIRTUAL);\n        cb(opaque);\n        lq_tcg_module_after_timer(timer_list->clock->type == QEMU_CLOCK_VIRTUAL);\n        qemu_mutex_lock(&timer_list->active_timers_lock);')]
    for before,after in edits_timer:
        if text.count(before)!=1:raise ValueError('timer integration anchor not unique: '+before)
        text=text.replace(before,after,1)
    unit=dist/'timers-native.c';unit.write_text(text)
    objects.append(compile_file(unit,entry,'timers',['-I'+str(path.parent)]))
    old,entry,path=native('hw/timer/armv7m_systick.c')
    text=path.read_text()
    systick_edits=[('#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "module_runner.h"'),
        ('    trace_systick_timer_tick();', '    if (lq_tcg_ptimer_core_trace(s->ptimer)) lq_tcg_module_trace_clock();\n    trace_systick_timer_tick();'),
        ('#define SYSTICK_ENABLE', '#include "'+(own/'systick_owner_prelude.inc').as_posix()+'"\n\n#define SYSTICK_ENABLE'),
        ('    SysTickState *s = opaque;\n    uint32_t val;',
         '    SysTickState *s = opaque;\n    LqSystickWork work = {.address=addr, .size=size, .attrs=attrs};\n    if (lq_systick_forward(s, LQ_SYS_READ, &work)) {*data=work.data;return work.result;}\n    uint32_t val;'),
        ('    SysTickState *s = opaque;\n\n    if (attrs.user)',
         '    SysTickState *s = opaque;\n    LqSystickWork work = {.address=addr, .value=value, .size=size, .attrs=attrs};\n    if (lq_systick_forward(s, LQ_SYS_WRITE, &work)) return work.result;\n\n    if (attrs.user)'),
        ('    SysTickState *s = SYSTICK(dev);\n\n    ptimer_transaction_begin',
         '    SysTickState *s = SYSTICK(dev);\n    LqSystickWork work = {0};\n    if (lq_systick_forward(s, LQ_SYS_RESET, &work)) return;\n\n    ptimer_transaction_begin'),
        ('static void systick_cpuclk_update(void *opaque, ClockEvent event)\n{\n    SysTickState *s = SYSTICK(opaque);',
         'static void systick_cpuclk_update(void *opaque, ClockEvent event)\n{\n    SysTickState *s = SYSTICK(opaque);\n    LqSystickWork work = {.clock_event=event};\n    if (lq_systick_forward(s, LQ_SYS_CPU_CLOCK, &work)) return;'),
        ('static void systick_refclk_update(void *opaque, ClockEvent event)\n{\n    SysTickState *s = SYSTICK(opaque);',
         'static void systick_refclk_update(void *opaque, ClockEvent event)\n{\n    SysTickState *s = SYSTICK(opaque);\n    LqSystickWork work = {.clock_event=event};\n    if (lq_systick_forward(s, LQ_SYS_REF_CLOCK, &work)) return;')]
    for before,after in systick_edits:
        if text.count(before)!=1:raise ValueError('SysTick integration anchor not unique: '+before)
        text=text.replace(before,after,1)
    text+='\n#include "'+(own/'systick_owner.inc').as_posix()+'"\n'
    unit=dist/'systick-native.c';unit.write_text(text)
    objects[objects.index(old)]=compile_file(unit,entry,'systick-native',['-I'+str(path.parent)]);replaced.append(old)
    for name in ['prepared_run.c','host_io.c','exit_gate.c','arm_run.c','arm_events.c','arm_systick.c','module_runner.c']:
        source=own/name
        if name=='module_runner.c' and args.pc_sample:
            source=dist/'module-runner-sample.c'
            source.write_text('#define lq_tcg_module_exec lq_sampled_module_exec\n#define lq_tcg_module_stop lq_sampled_module_stop\n'
                '#include "'+(own/name).as_posix()+'"\n#undef lq_tcg_module_exec\n#undef lq_tcg_module_stop\n'
                '#include "'+Path(__file__).with_name('module-pc-sampler.inc').resolve().as_posix()+'"\n')
        if name=='module_runner.c' and args.gate_probe:
            source=dist/'module-runner-probe.c'
            source.write_text('#define lq_tcg_module_stop lq_actual_module_stop\n#include "'+(own/name).as_posix()+'"\n'
                              '#undef lq_tcg_module_stop\n#include "'+Path(__file__).with_name('module-exit-gate-probe.inc').resolve().as_posix()+'"\n')
        objects.append(compile_file(source,cpu_entry,name[:-2]))
    objects.append(compile_file(ROOT/'engine/core/src/events.c',cpu_entry,'events'))
    rsp=dist/'owned-runner.rsp';rsp.write_text(' '.join(shlex.quote(obj) for obj in objects))
    block=re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',(base/'build.ninja').read_text(),re.M)
    flags=shlex.split(re.search(r'^ LINK_ARGS = (.+)$',block[1],re.M)[1])
    link_map=dist/'owned-runner.map'
    command=['cc','-m64','-shared','@'+str(rsp),*flags,'-Wl,-Map,'+str(link_map),'-Wl,--wrap=icount_set_ps_per_inst',
             '-Wl,--wrap=icount_set_time_dilation','-o',str(dist/'lqemu-arm.dll')]
    if args.gate_probe: command.append('-Wl,--wrap=lq_tcg_request_exit')
    if args.lto: command.append('-flto')
    if args.owned_o3 and args.lto: command.append('-O3')
    subprocess.run(command,cwd=base,check=True)
    if Path(archive_timer).name in link_map.read_text(errors='replace'):
        raise ValueError('retained timer archive member was unexpectedly linked alongside override')
    shutil.copy2(base/'qemu-system-arm.exe',dist/'qemu-system-arm.exe')
    deps={}
    for path in base.glob('*.dll'):
        if path.name=='lqemu-arm.dll':continue
        shutil.copy2(path,dist/path.name);deps[path.name]=sha(path)
    if any(sha(base/p)!=h for p,h in fingerprint.items()) or any(sha(base/p)!=h for p,h in identity.items()):
        raise ValueError('accepted producer changed during composition')
    if any(p.read_bytes()!=data for p,data in own_inputs.items()):
        raise ValueError('owned source changed during composition')
    snapshot=dist/'own-source-snapshot'
    for path,data in own_inputs.items():
        target=snapshot/path.relative_to(ROOT);target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data)
    report=dict(passed=True,exitGateProbe=args.gate_probe,scope='Isolated opt-in owned ARM runner/SysTick queue in retained library fiber; not production promotion, public CPU table, whole teardown or speed acceptance',
                build=str(base),dist=str(dist),baseAcceptanceSha256=sha(args.acceptance),inventorySha256=sha(args.inventory),
                baseIdentity=identity,exeSha256=sha(dist/'qemu-system-arm.exe'),dllSha256=sha(dist/'lqemu-arm.dll'),
                replacedObjects={p:fingerprint[p] for p in replaced},sources=sources,ownSources={p.relative_to(ROOT).as_posix():sha(p) for p in own_files},
                overriddenArchiveMember={archive_timer:archive_timer_sha},linkMapSha256=sha(link_map),
                objects={p.name:sha(p) for p in compiled},commands=commands,linkCommand=command,dependencies=deps,
                lto=args.lto,ownedO3=args.owned_o3,pcSampling=args.pc_sample,builderSha256=sha(Path(__file__)),compilerSha256=sha(Path(shutil.which('cc'))),
                ownSourceSnapshot=str(snapshot),
                baseObjectsSha256=hashlib.sha256(json.dumps(fingerprint,sort_keys=True).encode()).hexdigest(),rrEdits=edits,timerEdits=edits_timer,systickEdits=systick_edits)
    (dist/'owned-runner-build.json').write_text(json.dumps(report,indent=2)+'\n')
    args.output.write_text(json.dumps(report,indent=2)+'\n')
    print('Owned runner DLL linked: '+str(dist),flush=True)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['build','dist','acceptance','inventory','output']:p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--gate-probe',action='store_true',help='test-only held request across the native owner-fiber yield')
    p.add_argument('--lto',action='store_true',help='optimize composed units together without changing the accepted base objects')
    p.add_argument('--pc-sample',action='store_true',help='test-only Windows x64 PC sampling of the simulation owner thread')
    p.add_argument('--owned-o3',action='store_true',help='optimize only composed own runtime units at O3, preserving base-object options')
    build(p.parse_args())
