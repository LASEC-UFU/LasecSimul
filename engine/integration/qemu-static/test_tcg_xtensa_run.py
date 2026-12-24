#!/usr/bin/env python3
"""Exercise real LX6/LX7 slices without rebuilding or modifying reference artifacts.

This reuses existing native QEMU objects. Primitive campaigns and an optional
checked/service DLL have separate reports; none is a clean-source distribution.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import itertools
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import time


def sha(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, required=True)
    parser.add_argument('--toolchain', type=Path, required=True,
                        help='directory containing xtensa-esp32[-s3]-elf tools')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--owned-core', action='store_true', help='construct private Xtensa graphs without the legacy board')
    parser.add_argument('--retire', action='store_true', help='compose terminal RR/AS/TB retirement for owned graphs')
    parser.add_argument('--direct-owner',action='store_true',help='replace RR CPU hooks with an explicit caller-thread owner; requires owned/retire')
    parser.add_argument('--instance-manifest',type=Path,help='Core cold-loader report for tracked direct instances; requires direct-owner')
    parser.add_argument('--checked-provider',action='store_true',help='build a checked DLL with rational clock and retained one/two-core service; requires instance manifest')
    parser.add_argument('--separate-shared-control',action='store_true',help='negative control: allow shared addresses but allocate independent RAMBlocks; requires checked provider')
    parser.add_argument('--firmware-manifest',type=Path,help='verified Core cold-loader report for direct ELF execution')
    args = parser.parse_args()
    if args.retire and not args.owned_core:
        parser.error('--retire requires --owned-core')
    if args.direct_owner and not (args.retire and args.owned_core):
        parser.error('--direct-owner requires --owned-core --retire')
    if args.instance_manifest and not args.direct_owner:
        parser.error('--instance-manifest requires --direct-owner')
    if args.checked_provider and not args.instance_manifest:
        parser.error('--checked-provider requires --instance-manifest')
    if args.separate_shared_control and not args.checked_provider:
        parser.error('--separate-shared-control requires --checked-provider')
    if args.firmware_manifest and (not args.owned_core or args.retire):
        parser.error('direct firmware requires --owned-core without --retire')
    root = Path(__file__).resolve().parents[3]
    own = root / 'engine/cpu/tcg'
    here = Path(__file__).resolve().parent
    build = args.build.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    sdk = Path('C:/SourceCode/tools/msys64/ucrt64/bin')
    env = dict(os.environ, PATH=str(sdk) + os.pathsep + os.environ['PATH'])
    if args.retire:
        env['LASECSIMUL_LOOP_SKIP'] = '1'
    compiler = Path(shutil.which('cc', path=env['PATH'])).resolve()
    rows = json.loads((build / 'compile_commands.json').read_text())
    row = next(r for r in rows if r['file'].replace('\\', '/').endswith('/target/xtensa/cpu.c'))
    ninja = (build / 'build.ninja').read_text()
    target = re.search(r'^build qemu-system-xtensa\.exe: [^\n]+\n((?: [^\n]*\n)*)', ninja, re.M)
    assert target, 'Xtensa link recipe not found'
    objects = shlex.split(target[0].splitlines()[0].split(': c_LINKER_RSP ', 1)[1].split(' |', 1)[0])
    mains = [o for o in objects if o.endswith('system_main.c.obj')]
    assert len(mains) == 1
    flags = shlex.split(re.search(r'^ LINK_ARGS = (.+)$', target[1], re.M)[1])
    protected_paths = [build / p for p in objects]
    protected_paths += [build / n for n in ('qemu-system-xtensa.exe', 'build.ninja', 'compile_commands.json')]
    protected_paths += [build / f for f in flags if f.endswith('.a') and not Path(f).is_absolute()]
    protected_paths += [build / f[1:] for f in flags if f.startswith('@')]
    protected = {str(p): sha(p) for p in protected_paths}
    inputs = {str(p): sha(p) for p in [Path(__file__).resolve(), here/'tcg-xtensa-run-test.c',
              here/'xtensa-slice.S', own/'xtensa_run.c', own/'xtensa_run.h', own/'prepared_run.c',
              own/'prepared_run.h', own/'host_io.c', own/'host_io.h', own/'exit_gate.c', own/'exit_gate.h', compiler]}
    dependencies = {}
    if args.owned_core:
        for path in (own/'xtensa_core.c', own/'xtensa_core.h', here/'xtensa-core-fixture.inc'):
            inputs[str(path)] = sha(path)
    if args.direct_owner:
        for path in [here/'tcg-xtensa-direct-test.c',*[own/n for n in ('xtensa_direct.c','xtensa_direct.h','xtensa_direct_rr.c')]]:
            inputs[str(path)]=sha(path)
    instance_firmware=None
    if args.instance_manifest:
        instance_firmware=json.loads(args.instance_manifest.read_text())
        assert instance_firmware['passed'] and instance_firmware['compilers']==['gcc','msvc'] and len(instance_firmware['nativeCases'])==4
        for group in ('inputs','artifacts'):
            for path,digest in instance_firmware[group].items():assert sha(path)==digest,path
        for path in [args.instance_manifest.resolve(),here/'tcg-xtensa-instance-test.c',here/'xtensa-map.S',
                     *[own/n for n in ('host_map.c','host_map.h','xtensa_map.c','xtensa_map.h','xtensa_instance.c','xtensa_instance.h','xtensa_core_chip.c','xtensa_core_chip.h','registers.h','registers.inc','debug_points.c','debug_points.h')],
                     root/'engine/chips/src/chip.c',root/'engine/chips/src/chip_cpu.c']:
            inputs[str(path)]=sha(path)
    firmware=None
    if args.firmware_manifest:
        firmware=json.loads(args.firmware_manifest.read_text())
        assert firmware['passed'] and firmware['compilers']==['gcc','msvc'] and len(firmware['nativeCases'])==4
        for group in ('inputs','artifacts'):
            for path,digest in firmware[group].items():assert sha(path)==digest,path
        for path in [args.firmware_manifest.resolve(),here/'xtensa-firmware-fixture.inc',
                     own/'xtensa_core_chip.c',own/'xtensa_core_chip.h',
                     root/'engine/chips/src/chip.c',root/'engine/chips/src/chip_cpu.c',
                     root/'engine/chips/include/lqemu/chip.h',root/'engine/chips/include/lqemu/chip_cpu.h']:
            inputs[str(path)]=sha(path)
    if args.retire:
        for path in [here/'cpu-address-space-retire.inc',here/'xtensa-retire-fixture.inc', *[own/name for name in (
                'xtensa_retire.h','xtensa_core_retire.inc','xtensa_address_space.inc',
                'xtensa_owner_rr.inc','xtensa_retire_tb.inc','xtensa_retire_trace.inc')]]:
            inputs[str(path)] = sha(path)
    commands = []
    overlay=None;clock_generated={}
    if args.checked_provider:
        import stage_clock
        native_source=(build/'../src').resolve()
        native_names=('accel/tcg/icount-common.c','include/sysemu/cpu-timers.h','system/vnext_b.c')
        originals={name:(native_source/name).read_text() for name in native_names}
        payloads,clock_sources=stage_clock.project_clock_files(originals)
        for path in [Path(stage_clock.__file__).resolve(),*[native_source/name for name in native_names],*clock_sources,
                     *[own/name for name in ('xtensa_runtime.c','xtensa_runtime.h','xtensa_engine.c','xtensa_rcu.inc','exclusive_idle.c','exclusive_idle.h','clock_capture.inc','clock_capture.h','clock_restore.inc','clock_restore.h','clock_idle.inc','clock_idle.h','clock_frequency.inc','clock_frequency.h','clock_wire.c','clock_wire.h','clock_translate.c')],
                     root/'engine/cpu/src/engines.c']:
            inputs[str(path)]=sha(path)
        overlay=output/'clock-overlay'
        for name,payload in payloads.items():
            if name=='accel/tcg/lqemu-rational-clock.inc':
                old=b'int desired = setting && !strcmp(setting, "rational");'
                assert payload.count(old)==1
                payload=payload.replace(old,b'int desired = 1; (void)setting; /* fixed rational provider profile */')
            dest=overlay/name;dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(payload);clock_generated[str(dest)]=sha(dest)
        consumers=subprocess.check_output(['rg','-l','IcountMark',str(native_source),'-g','*.c','-g','*.h'],text=True).splitlines()
        mark_consumers=sorted(Path(path).relative_to(native_source).as_posix() for path in consumers)
        assert mark_consumers==['accel/tcg/icount-common.c','accel/tcg/loop-trace.c','include/sysemu/cpu-timers.h'],mark_consumers

    def run(command, name, cwd=build, extra=None, timeout=90, failure=None):
        started = time.monotonic()
        try:
            result = subprocess.run([str(x) for x in command], cwd=cwd, env=dict(env, **(extra or {})),
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
            data = result.stdout
        except subprocess.TimeoutExpired as error:
            (output/(name+'.log')).write_bytes(error.stdout or b'')
            raise
        log = output/(name+'.log')
        log.write_bytes(data)
        commands.append(dict(command=[str(x) for x in command], cwd=str(cwd), returncode=result.returncode,
                             elapsedSeconds=time.monotonic()-started, log=log.name, logSha256=sha(log)))
        text = data.decode(errors='replace')
        if failure:
            prefix='XTENSA INSTANCE check ' if args.instance_manifest else 'XTENSA check '
            assert result.returncode != 0 and prefix in text and failure in text, (name, result.returncode, text[-2500:])
        else:
            assert result.returncode == 0, (name, result.returncode, text[-2500:])
        return text

    def compile_unit(source,obj,template,name):
        command = list(template.get('arguments') or shlex.split(template['command']))
        command[0] = str(compiler)
        command[1:1] = ['-I'+str(own), '-I'+str(root/'engine/cpu/include')]
        if args.firmware_manifest or args.instance_manifest:
            command[1:1]=['-I'+str(root/'engine/chips/include')]
        if args.firmware_manifest:
            command.insert(1,'-DLQEMU_XTENSA_IMAGE_EXPERIMENT=1')
        if name.startswith('compile-native-'):
            native_path = (Path(template['directory'])/template['file']).resolve()
            command.insert(1, '-I'+str(native_path.parent))
        if args.owned_core:
            command.insert(1, '-DLQEMU_XTENSA_CORE_PROBE=1')
        if args.retire:
            command.insert(1, '-DLQEMU_XTENSA_RETIRE_EXPERIMENT=1')
        if args.direct_owner:
            command[1:1]=['-DLQEMU_XTENSA_DIRECT_EXPERIMENT=1','-Werror']
        if args.checked_provider:
            if args.separate_shared_control:command[1:1]=['-DLQEMU_TCG_SHARED_SEPARATE_BLOCK_CONTROL=1']
            command[1:1]=['-DLQEMU_XTENSA_CLOCK_EXPERIMENT=1','-DLQEMU_WITH_TCG_XTENSA_CHECKED=1','-DLQEMU_TCG_SHARED_MAP_EXPERIMENT=1',
                '-iquote',str(overlay/'include'),'-iquote',str(overlay/'accel/tcg'),
                '-I'+str(overlay/'include'),'-I'+str(overlay/'accel/tcg'),'-I'+str(root/'engine/core/include')]
        for flag, value in (('-c', str(source)), ('-o', str(obj)), ('-MF', str(obj)+'.d'), ('-MQ', str(obj))):
            if flag in command:
                command[command.index(flag)+1] = value
        run(command, name)
        dep = Path(str(obj)+'.d').read_text().replace('\\\n', ' ')
        dep = re.split(r':\s', dep, maxsplit=1)[1]
        for token in re.findall(r'(?:\\[ \t#]|[^\s])+', dep):
            path = Path(re.sub(r'\\([ \t#])', r'\1', token).replace('$$', '$'))
            if not path.is_absolute():
                path = build/path
            path = path.resolve()
            if args.checked_provider:
                assert path!=(build/'../src/include/sysemu/cpu-timers.h').resolve(),('original IcountMark header used',source)
            dependencies[str(path)] = sha(path)
    extras = []
    units = [here/'tcg-xtensa-run-test.c', own/'xtensa_run.c', own/'prepared_run.c', own/'host_io.c', own/'exit_gate.c']
    if args.direct_owner:
        units[0]=here/'tcg-xtensa-direct-test.c';units.append(own/'xtensa_direct.c')
    if args.instance_manifest:
        units[0]=here/'tcg-xtensa-instance-test.c'
        units += [own/n for n in ('host_map.c','xtensa_map.c','xtensa_instance.c','xtensa_core_chip.c','debug_points.c')]
        units += [root/'engine/chips/src/chip.c',root/'engine/chips/src/chip_cpu.c']
    if args.checked_provider:
        units[0]=own/'xtensa_runtime.c'
        units += [own/n for n in ('xtensa_engine.c','exclusive_idle.c','clock_wire.c','clock_translate.c')]
        units.append(root/'engine/cpu/src/engines.c')
    if args.owned_core:
        units.append(own/'xtensa_core.c')
    if args.firmware_manifest:
        units += [own/'xtensa_core_chip.c',root/'engine/chips/src/chip.c',root/'engine/chips/src/chip_cpu.c']
    for i, source in enumerate(units):
        obj = output/('own-%d.obj' % i)
        compile_unit(source,obj,row,'compile-%d' % i)
        extras.append(str(obj))
    objects[objects.index(mains[0])] = extras[0]
    objects += extras[1:]
    generated = dict(clock_generated)
    if args.retire:
        compositions=[('system/physmem.c','xtensa_address_space.inc'),
                                ('accel/tcg/tb-maint.c','xtensa_retire_tb.inc'),
                                ('accel/tcg/loop-trace.c','xtensa_retire_trace.inc'),
                                ('accel/tcg/tcg-accel-ops-rr.c','xtensa_owner_rr.inc')]
        if args.instance_manifest:compositions += [('target/xtensa/helper.c',None),('gdbstub/gdbstub.c','registers.inc')]
        if args.checked_provider:compositions += [('accel/tcg/icount-common.c',None),('util/rcu.c','xtensa_rcu.inc')]
        for suffix,addition in compositions:
            candidates=[r for r in rows if r['file'].replace('\\','/').endswith('/'+suffix)]
            if suffix=='gdbstub/gdbstub.c':
                candidates=[r for r in candidates if 'libgdb_system.a.p' in r.get('command','') or 'libgdb_system.a.p' in ' '.join(r.get('arguments',[]))]
            assert len(candidates)==1,(suffix,len(candidates))
            template=candidates[0]
            original = (Path(template['directory'])/template['file']).resolve()
            inputs[str(original)] = sha(original)
            source = output/('native-'+Path(suffix).name)
            if args.checked_provider and suffix=='accel/tcg/icount-common.c':
                text='#include "qemu/osdep.h"\n#include "sysemu/cpu-timers.h"\nvoid lq_retained_start_warp_timer(void);\n#define icount_start_warp_timer lq_retained_start_warp_timer\n'
                text+=(overlay/suffix).read_text()+'\n#undef icount_start_warp_timer\n'
                text+=''.join('#include "'+(own/name).as_posix()+'"\n' for name in ('clock_capture.inc','clock_restore.inc','clock_idle.inc'))
                text+='void icount_start_warp_timer(void){if(!lq_tcg_clock_warp_held())lq_retained_start_warp_timer();}\n'
            elif args.checked_provider and suffix=='util/rcu.c':
                text=original.read_text()
                for old,new in [('void rcu_register_thread(void)','static void lq_xtensa_rcu_register_raw(void)'),
                                ('void rcu_unregister_thread(void)','static void lq_xtensa_rcu_unregister_raw(void)'),
                                ('static void __attribute__((__constructor__)) rcu_init(void)','static void lq_xtensa_rcu_initialize(void)')]:
                    assert text.count(old)==1,old;text=text.replace(old,new)
            elif args.instance_manifest and suffix=='target/xtensa/helper.c':
                text=original.read_text();before='    if (ret == 0) {\n        hwaddr page = paddr & TARGET_PAGE_MASK;'
                assert text.count(before)==1
                text=text.replace(before,'    if (ret == 0) ret = lq_tcg_xtensa_map_policy(cs, address, paddr, size, access_type, &access, &page_size);\n'+before)
                text='#include "qemu/osdep.h"\n#include "xtensa_map.h"\n'+text+'\nbool lq_tcg_xtensa_map_policy_linked(void){return true;}\n'
            elif args.direct_owner and suffix.endswith('tcg-accel-ops-rr.c'):
                text='#include "'+(own/'xtensa_direct_rr.c').as_posix()+'"\n'
            elif suffix=='system/physmem.c':
                text = original.read_text()
                before = 'void cpu_address_space_destroy(CPUState *cpu, int asidx)'
                assert text.count(before)==1
                text = text.replace(before,'#include "'+(here/'cpu-address-space-retire.inc').as_posix()+'"\n'+before)
                before = '    g_free_rcu(cpuas->as, rcu);'
                assert text.count(before)==1
                text = text.replace(before,'    lq_cpu_address_space_free_after_retire(cpuas->as);')
            elif suffix.endswith('tcg-accel-ops-rr.c'):
                text = original.read_text()
                changes = [('    while (1) {','    while (!lq_tcg_xtensa_owner_stopping()) {'),
                    ('        rr_wait_io_event();','        if (lq_tcg_xtensa_owner_stopping()) break;\n        rr_wait_io_event();'),
                    ('    g_assert_not_reached();','    xtensa_rr_finish(&force_rcu);\n    return NULL;')]
                for before,after in changes:
                    assert text.count(before)==1, (suffix,before)
                    text = text.replace(before,after)
                text = '#include "qemu/osdep.h"\n#include "qemu/notify.h"\n#include "xtensa_retire.h"\nstatic void xtensa_rr_finish(Notifier *);\n'+text
            else:
                text = '#include "'+original.as_posix()+'"\n'
            if addition and not (args.direct_owner and suffix.endswith('tcg-accel-ops-rr.c')):
                text += '\n#include "'+(own/addition).as_posix()+'"\n'
            source.write_text(text,encoding='utf-8',newline='\n');generated[str(source)]=sha(source)
            obj = source.with_suffix('.obj')
            compile_unit(source,obj,template,'compile-native-'+Path(suffix).stem)
            command = list(template.get('arguments') or shlex.split(template['command']))
            old = command[command.index('-o')+1]
            if suffix in ('gdbstub/gdbstub.c','util/rcu.c') and objects.count(old)==0:
                # Define every symbol of this archive member before archives,
                # so the old member (including its constructor) is not pulled.
                protected[str(build/old)]=sha(build/old)
                objects.insert(0,str(obj));continue
            assert objects.count(old)==1, old
            objects[objects.index(old)]=str(obj)
    rsp = output/'probe.rsp'
    rsp.write_text(' '.join(shlex.quote(p) for p in objects), encoding='utf-8')
    exe = output/('lqemu-cpu-xtensa.dll' if args.checked_provider else 'xtensa-run-test.exe')
    wrappers = ['-Wl,--wrap=qemu_vfree'] if args.retire else []
    runner_wrappers=[] if args.direct_owner else ['-Wl,--wrap=tcg_cpu_exec','-Wl,--wrap=lq_tcg_xtensa_run_prepared']
    if args.instance_manifest:
        wrappers=[]
        runner_wrappers=['-Wl,--wrap='+name for name in ('lq_tcg_xtensa_map_policy','lq_tcg_host_map_debug','tb_flush','lq_tcg_host_map_reclaimed')]
    extra_link=[]
    if args.checked_provider:
        wrappers=[];runner_wrappers=[]
        exports=output/'exports.def';exports.write_text('EXPORTS\n lq_cpu_engine_checked\n lq_cpu_clock_api\n lq_cpu_idle_api\n lq_cpu_service_api\n lq_cpu_service_time_api\n lq_cpu_service_sync_api\n')
        generated[str(exports)]=sha(exports);extra_link=['-shared','-Wl,--exclude-all-symbols',str(exports)]
    run([compiler, '-m64', '@'+str(rsp), *flags, *runner_wrappers, *wrappers, *extra_link,'-o', exe], 'link')
    if args.checked_provider:
        objdump=Path(shutil.which('objdump',path=env['PATH'])).resolve();inputs[str(objdump)]=sha(objdump)
        queue=[exe];copied={}
        while queue:
            item=queue.pop();data=run([objdump,'-p',item],'imports-'+item.stem)
            for name in re.findall(r'DLL Name:\s*(\S+)',data):
                source=sdk/name
                if not source.exists() or name in copied:continue
                dest=output/name;shutil.copy2(source,dest);copied[name]=dict(source=str(source),path=str(dest),sha256=sha(source));queue.append(dest)
        for group in (inputs,protected,dependencies,generated):
            for path,digest in group.items():assert sha(path)==digest,('input/reference changed',path)
        for record in copied.values():assert sha(record['path'])==record['sha256'] and sha(record['source'])==record['sha256']
        report=dict(passed=True,scope='build-only experimental checked Xtensa DLL; functional acceptance requires Core clients',
            checkedProvider=True,functionalAcceptance=False,maxCores=2,sharedRamBlockViews=True,separateSharedControl=args.separate_shared_control,nativeObjectReuse=True,rationalClockRequired=True,
            rcuConstructorDeferred=True,modulePinnedOnActivation=True,nativeRuntimeRestart=False,moduleUnload=False,
            physicalCyclesExact=False,inputs=inputs,protected=protected,dependencyHashes=dependencies,generated=generated,
            commands=commands,provider=str(exe),providerSha256=sha(exe),runtimeDependencies=copied,markConsumers=mark_consumers,
            coldManifest=str(args.instance_manifest.resolve()),coldManifestSha256=sha(args.instance_manifest))
        (output/'report.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
        print(json.dumps(dict(passed=True,buildOnly=True,provider=str(exe),output=str(output))));return
    if instance_firmware:
        runs=[];controls=[];programs={}
        for model in ('esp32','esp32s3'):
            prefix=args.toolchain.resolve()/('xtensa-'+model+'-elf-');assembler=Path(str(prefix)+'as.exe');objcopy=Path(str(prefix)+'objcopy.exe')
            for tool in (assembler,objcopy):inputs[str(tool)]=sha(tool)
            for value in (77,78):
                obj=output/(model+'-map-'+str(value)+'.obj');binary=obj.with_suffix('.bin')
                run([assembler,'--no-transform','--defsym','VALUE='+str(value),'-o',obj,here/'xtensa-map.S'],obj.stem+'-assemble')
                run([objcopy,'-O','binary','-j','.text',obj,binary],obj.stem+'-objcopy');programs[model,value]=str(binary)
        for case in instance_firmware['nativeCases']:
            for path,digest in [(case['plan'],case['planSha256']),(case['descriptor'],case['descriptorSha256'])]:assert sha(path)==digest;inputs[path]=digest
            command=[exe,'-M','lqemu-xtensa-instance-probe','-S','-nodefaults','-display','none','-monitor','none','-serial','null','-nic','none','-icount','shift=0,align=off,sleep=off']
            def execute(name,core=0,driver='main',control='normal',failure=None):
                return run(command,name,extra=dict(LQEMU_XTENSA_DESCRIPTOR=case['descriptor'],LQEMU_XTENSA_PLAN=case['plan'],
                    LQEMU_XTENSA_CORE=str(core),LQEMU_XTENSA_ENTRY=str(case['entry']),LQEMU_XTENSA_SIGNATURE=str(case['signature']),
                    LQEMU_XTENSA_ZERO=str(case['zeroWord']),LQEMU_XTENSA_AFTER_WAITI=str(case['afterWaiti']),
                    LQEMU_XTENSA_DRIVER_THREAD=driver,LQEMU_XTENSA_S3=str(int(case['model']=='esp32s3')),
                    LQEMU_XTENSA_MAP_PROGRAM=programs[case['model'],77],LQEMU_XTENSA_MAP_PATCH=programs[case['model'],78],
                    LQEMU_XTENSA_MAP_CONTROL=control),timeout=30,failure=failure)
            for core,driver in itertools.product((0,1),('main','worker')):
                name=case['name']+'-first-'+str(core)+'-'+driver;data=execute(name,core,driver)
                assert 'XTENSA INSTANCE PASS driver='+driver+' cpusFreed=2 graphsFreed=2 bufferLeases=retired' in data
                assert 'policy=RWX partialPage=checked nativeBusFault=preserved debugMMIO=refused aliasSMC=78' in data
                elf=re.findall(r'XTENSA INSTANCE ELF core=(\d+) entry=(\d+) pc=(\d+) cycles=(\d+)',data)
                assert [int(row[0]) for row in elf]==[core,1-core]
                assert all([int(row[1]),int(row[2]),int(row[3])]==[case['entry'],case['afterWaiti'],16 if case['model']=='esp32s3' else 15] for row in elf)
                runs.append(dict(name=name,kind='elf',model=case['model'],firstCore=core,driver=driver,entry=case['entry'],passed=True,log=name+'.log',logSha256=sha(output/(name+'.log'))))
            if '-even' in case['name']:
                for core,driver in itertools.product((0,1),('main','worker')):
                    name=case['name']+'-empty-first-'+str(core)+'-'+driver;data=execute(name,core,driver,control='empty')
                    assert 'XTENSA INSTANCE EMPTY driver='+driver+' first='+str(core)+' cpusFreed=2 graphsFreed=2 zeroMaps=1' in data
                    runs.append(dict(name=name,kind='empty',model=case['model'],firstCore=core,driver=driver,passed=True,log=name+'.log',logSha256=sha(output/(name+'.log'))))
                for control,failure in [('skip-policy','XTENSA_CPU(native(core))->env.sregs[EXCCAUSE]==cause'),('skip-partial-refill','XTENSA_CPU(native(core))->env.sregs[EXCCAUSE]==cause'),('skip-debug-flush','XTENSA_CPU(native(core))->env.regs[2]==78'),('early-map-receipt','status==-EAGAIN || status==-EBUSY')]:
                    name=case['name']+'-negative-'+control;execute(name,control=control,failure=failure)
                    controls.append(dict(name=name,detected=True,log=name+'.log',logSha256=sha(output/(name+'.log'))))
        for group in (inputs,protected,dependencies,generated):
            for path,digest in group.items():assert sha(path)==digest,('input/reference changed',path)
        report=dict(passed=True,scope='tracked direct Xtensa instances and R/W/X map policy; public checked bootstrap pending',
            directOwner=True,checkedProvider=False,nativeObjectReuse=True,nativeRuntimeRestart=False,moduleUnload=False,
            physicalCyclesExact=False,simultaneousCores=False,inputs=inputs,protected=protected,dependencyHashes=dependencies,
            generated=generated,commands=commands,runs=runs,controls=controls,exe=str(exe),exeSha256=sha(exe),
            coldManifest=str(args.instance_manifest.resolve()),coldManifestSha256=sha(args.instance_manifest))
        (output/'report.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
        print(json.dumps(dict(passed=True,runs=len(runs),controls=len(controls),output=str(output))));return
    if args.direct_owner:
        runs=[];controls=[]
        for model in ('esp32','esp32s3'):
            prefix=args.toolchain.resolve()/('xtensa-'+model+'-elf-')
            assembler=Path(str(prefix)+'as.exe');objcopy=Path(str(prefix)+'objcopy.exe')
            for tool in (assembler,objcopy):inputs[str(tool)]=sha(tool)
            guest=output/(model+'.obj');code=output/(model+'.bin')
            defines=['--defsym','LQEMU_S3=1'] if model=='esp32s3' else []
            run([assembler,'--no-transform',*defines,'-o',guest,here/'xtensa-slice.S'],model+'-assemble')
            run([objcopy,'-O','binary','-j','.text',guest,code],model+'-objcopy')
            command=[exe,'-M','lqemu-xtensa-core-probe','-S','-nodefaults','-display','none','-monitor','none','-serial','null','-nic','none','-icount','shift=0,align=off,sleep=off']
            def execute(name,hz=160000000,core=0,driver='main',control='normal',failure=None):
                return run(command,name,extra=dict(LQEMU_XTENSA_MODEL=model,LQEMU_XTENSA_CORE=str(core),
                    LQEMU_XTENSA_HZ=str(hz),LQEMU_XTENSA_CODE=str(code),LQEMU_XTENSA_DRIVER_THREAD=driver,
                    LQEMU_XTENSA_CONTROL=control),timeout=30,failure=failure)
            for hz,core,driver in itertools.product((12000000,160000000,240000000),(0,1),('main','worker')):
                name=model+'-'+str(hz)+'-core-'+str(core)+'-'+driver;data=execute(name,hz,core,driver)
                assert 'XTENSA DIRECT END driver='+driver+' rrThreads=0 callbacksOnCaller=2' in data
                expected=201378+(model=='esp32s3')
                assert re.search(r'XTENSA DIRECT PASS model='+model+r' cycles='+str(expected)+r' read=201371 write=201373 callbacks=2 zeroExits=\d+',data)
                assert 'XTENSA RETIRE old-reader=held early-release=refused owner=direct-drained' in data
                assert 'XTENSA RETIRE cpus=0 cpuFreed=2 graphsFreed=2 timers=0 er=0 nativeRestart=refused' in data
                assert 'XTENSA STORAGE jumpCachesFreed=2 extensionsFreed='+('2' if model=='esp32s3' else '0') in data
                assert 'XTENSA AS storageFreed=4' in data
                assert 'XTENSA IRQ wake=1 handler=1 epc=preserved level=cleared' in data
                observed=[int(x) for x in re.findall(r'XTENSA row budget=(\d+)',data)]
                assert observed==[0,1,2,3,7,31,255,65535,65536,70001]
                pc=0x40378000 if model=='esp32s3' else 0x40080000;start=pc;a2=0xdeadbeef
                for budget,actual_pc,actual_a2 in re.findall(r'XTENSA row budget=(\d+) pc=(\d+) a2=(\d+)',data):
                    for _ in range(int(budget)):
                        if pc==start:pc,a2=start+3,0
                        elif pc==start+3:pc,a2=start+6,a2+1
                        else:assert pc==start+6;pc=start+3
                    assert (int(actual_pc),int(actual_a2))==(pc,a2)
                runs.append(dict(model=model,hz=hz,core=core,driver=driver,cycles=expected,passed=True,log=name+'.log',logSha256=sha(output/(name+'.log'))))
            for control,failure in [('overshoot','result.result.instructions==result.result.cycles'),('sleep-as-budget','result.result.stop==LQ_STOP_SLEEP'),('step-as-breakpoint','result.result.stop==LQ_STOP_STEP')]:
                name=model+'-negative-'+control;execute(name,control=control,failure=failure)
                controls.append(dict(model=model,control=control,detected=True,log=name+'.log',logSha256=sha(output/(name+'.log'))))
        for group in (inputs,protected,dependencies,generated):
            for path,digest in group.items():assert sha(path)==digest,('input/reference changed',path)
        report=dict(passed=True,scope='explicit direct Xtensa owner; same caller execution/MMIO and terminal graph retirement',
            directOwner=True,rrThreadCreated=False,ownerFiberCreated=False,checkedProvider=False,nativeRuntimeRestart=False,
            moduleUnload=False,physicalCyclesExact=False,simultaneousCores=False,nativeObjectReuse=True,
            inputs=inputs,protected=protected,dependencyHashes=dependencies,generated=generated,commands=commands,
            runs=runs,controls=controls,exe=str(exe),exeSha256=sha(exe))
        (output/'report.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
        print(json.dumps(dict(passed=True,runs=len(runs),controls=len(controls),output=str(output))));return
    if firmware:
        runs=[]
        for case in firmware['nativeCases']:
            assert sha(case['plan'])==case['planSha256'] and sha(case['descriptor'])==case['descriptorSha256']
            for path,digest in [(case['plan'],case['planSha256']),(case['descriptor'],case['descriptorSha256'])]:inputs[path]=digest
            for core in (0,1):
                name=case['name']+'-core-'+str(core)
                data=run([exe,'-M','lqemu-xtensa-core-probe','-S','-nodefaults','-display','none','-monitor','none',
                    '-serial','null','-nic','none','-icount','shift=0,align=off,sleep=off'],name,
                    extra=dict(LQEMU_XTENSA_MODEL=case['model'],LQEMU_XTENSA_CORE=str(core),LQEMU_XTENSA_HZ=str(case['hz']),
                        LQEMU_XTENSA_PLAN=case['plan'],LQEMU_XTENSA_DESCRIPTOR=case['descriptor'],
                        LQEMU_XTENSA_ENTRY=str(case['entry']),LQEMU_XTENSA_AFTER_WAITI=str(case['afterWaiti']),
                        LQEMU_XTENSA_SIGNATURE=str(case['signature']),LQEMU_XTENSA_ZERO=str(case['zeroWord']),LQEMU_XTENSA_CONTROL='normal'),timeout=30)
                assert 'XTENSA FIRMWARE PASS' in data
                match=re.search(r'XTENSA FIRMWARE entry=(\d+) pc=(\d+) signature=(\d+) bss=(\d+) cycles=(\d+)',data)
                assert match and [int(x) for x in match.groups()]==[case['entry'],case['afterWaiti'],0x11223345,42,16 if case['model']=='esp32s3' else 15]
                runs.append(dict(name=name,model=case['model'],core=core,entry=case['entry'],passed=True,log=name+'.log',logSha256=sha(output/(name+'.log'))))
        for group in (inputs,protected,dependencies):
            for path,digest in group.items():assert sha(path)==digest,path
        report=dict(passed=True,scope='Core cold-loaded direct ELF executed by native Xtensa; no checked provider/ROM boot',
            nativeObjectReuse=True,checkedProvider=False,simultaneousCores=False,inputs=inputs,protected=protected,
            dependencyHashes=dependencies,commands=commands,runs=runs,exe=str(exe),exeSha256=sha(exe),
            coldManifest=str(args.firmware_manifest.resolve()),coldManifestSha256=sha(args.firmware_manifest))
        (output/'report.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
        print(json.dumps(dict(passed=True,firmwareRuns=len(runs),output=str(output))))
        return
    runs, controls = [], []
    for model in ('esp32', 'esp32s3'):
        prefix = args.toolchain.resolve()/('xtensa-'+model+'-elf-')
        assembler = Path(str(prefix)+'as.exe')
        objcopy = Path(str(prefix)+'objcopy.exe')
        objdump = Path(str(prefix)+'objdump.exe')
        for tool in (assembler, objcopy, objdump):
            inputs[str(tool)] = sha(tool)
        guest = output/(model+'.obj')
        code = output/(model+'.bin')
        defines = ['--defsym', 'LQEMU_S3=1'] if model=='esp32s3' else []
        run([assembler, '--no-transform', *defines, '-o', guest, here/'xtensa-slice.S'], model+'-assemble')
        run([objcopy, '-O', 'binary', '-j', '.text', guest, code], model+'-objcopy')
        disassembly = run([objdump, '-d', guest], model+'-disassembly')
        assert re.search(r'\b0:\s+\S+\s+movi\s+a2,', disassembly)
        rom = root/'devices/qemu-esp32/bin'/model/'rom/bin'
        if not args.owned_core:
            for path in rom.glob('*.bin'):
                inputs[str(path)] = sha(path)
        command = [exe, '-M', 'lqemu-xtensa-core-probe' if args.owned_core else model, '-S', '-nodefaults', '-display', 'none',
                   '-monitor', 'none', '-serial', 'null', '-nic', 'none',
                   '-icount', 'shift=0,align=off,sleep=off']
        if not args.owned_core:
            command += ['-L',rom]
        for hz,core in itertools.product((12000000,160000000,240000000) if args.owned_core else (160000000,), (0,1)):
            name = model+'-'+str(hz)+'-core-'+str(core)
            data = run(command, name,
                       extra=dict(LQEMU_XTENSA_MODEL=model, LQEMU_XTENSA_CORE=str(core),
                                  LQEMU_XTENSA_CODE=str(code), LQEMU_XTENSA_CONTROL='normal', LQEMU_XTENSA_HZ=str(hz)), timeout=30)
            if args.owned_core:
                assert 'XTENSA GRAPH cores=2 private=2 shared=1 globalMappings=0 hz='+str(hz)+' extension='+('2' if model=='esp32s3' else '0') in data
                assert 'XTENSA IRQ wake=1 handler=1 epc=preserved level=cleared' in data
            if args.retire:
                assert 'XTENSA RETIRE old-reader=held early-release=refused owner=joined' in data
                assert 'XTENSA RETIRE cpus=0 cpuFreed=2 graphsFreed=2 timers=0 er=0 nativeRestart=refused' in data
                assert 'XTENSA STORAGE jumpCachesFreed=2 extensionsFreed='+('2' if model=='esp32s3' else '0') in data
                assert 'XTENSA AS storageFreed=4' in data
                tb = re.findall(r'XTENSA TB before=(\d+) after=(\d+)',data)
                assert len(tb)==2 and int(tb[0][0])>0 and all(int(after)==0 for _,after in tb)
                traces = re.findall(r'XTENSA TRACE freed=(\d+) heads=0',data)
                assert len(traces)==2 and sum(int(x) for x in traces)>=1
            assert 'XTENSA PASS model='+model in data
            observed = [int(x) for x in re.findall(r'XTENSA row budget=(\d+)', data)]
            assert observed == [0,1,2,3,7,31,255,65535,65536,70001], observed
            base = 0x40080000 if model == 'esp32' else 0x40378000
            pc, a2 = base, 0xdeadbeef
            for budget, actual_pc, actual_a2 in re.findall(r'XTENSA row budget=(\d+) pc=(\d+) a2=(\d+)', data):
                for _ in range(int(budget)):
                    if pc == base:
                        pc, a2 = base+3, 0
                    elif pc == base+3:
                        pc, a2 = base+6, a2+1
                    else:
                        assert pc == base+6
                        pc = base+3
                assert (int(actual_pc), int(actual_a2)) == (pc, a2)
            total = sum(observed)+3+2+8+3+1+(model=='esp32s3')+args.owned_core
            if model=='esp32s3':
                assert 'XTENSA TIE accx=0 q3=preserved pc='+str(base+0x63) in data
            assert re.search(r'XTENSA PASS model='+model+r' stages=10 cycles='+str(total)+r' reads=2 writes=2 checks=\d+', data)
            mmio = re.search(r'XTENSA MMIO read0=(\d+) write0=(\d+) read1=(\d+) write1=(\d+)', data)
            start = sum(observed)+3+2
            assert mmio and [int(x) for x in mmio.groups()] == [start,start+2,start+8,start+10]
            refill = re.search(r'XTENSA refill granted=(\d+) slots=(\d+)', data)
            assert refill and all(int(x) >= 65536 for x in refill.groups())
            runs.append(dict(model=model, core=core, hz=hz, passed=True, budgets=observed,
                             cycles=total, mmioCycles=[int(x) for x in mmio.groups()],
                             log=name+'.log', logSha256=sha(output/(name+'.log'))))
        for control, failure in [('overshoot', '!result.result.cycles'),
                                 ('sleep-as-budget', 'result.result.stop==LQ_STOP_SLEEP'),
                                 ('step-as-breakpoint', 'result.result.stop==LQ_STOP_STEP')]:
            name = model+'-negative-'+control
            run(command, name, extra=dict(LQEMU_XTENSA_MODEL=model, LQEMU_XTENSA_CORE='0',
                LQEMU_XTENSA_CODE=str(code), LQEMU_XTENSA_CONTROL=control, LQEMU_XTENSA_HZ='160000000'), timeout=30, failure=failure)
            controls.append(dict(model=model, control=control, detected=True,
                                 log=name+'.log', logSha256=sha(output/(name+'.log'))))
    for group in (inputs, protected, dependencies, generated):
        for path, digest in group.items():
            assert sha(path) == digest, ('input/reference changed', path)
    report = dict(passed=True, scope='owned Xtensa graph' if args.owned_core else 'prepared Xtensa execution primitive; native object reuse',
                  ownedCore=args.owned_core,
                  nativeObjectReuse=True, cpuGraphRetirement=args.retire, nativeRuntimeRestart=False,
                  checkedProvider=False, physicalCyclesExact=False, simultaneousCores=False,
                  inputs=inputs, protected=protected, dependencyHashes=dependencies,
                  commands=commands, runs=runs, controls=controls, generated=generated,
                  exe=str(exe), exeSha256=sha(exe))
    (output/'report.json').write_text(json.dumps(report, indent=2)+'\n', encoding='utf-8')
    print(json.dumps(dict(passed=True, runs=len(runs), controls=len(controls), output=str(output))))


if __name__ == '__main__':
    main()
