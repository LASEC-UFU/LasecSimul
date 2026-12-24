"""Check real Arduino refusal/recovery and detailed SAM diagnostics; never approve boot.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
import uuid
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('core', 'pio', 'sdk', 'arduino', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--warm-build', type=Path)
    parser.add_argument('--reuse-binaries', type=Path)
    parser.add_argument('--smoke', action='store_true')
    args = parser.parse_args()
    core, pio, sdk, arduino = [json.loads(getattr(args, name).read_text(encoding='utf-8')) for name in ('core', 'pio', 'sdk', 'arduino')]
    assert core['passed'] and pio['passed'] and sdk['passed'] and arduino['compiled'] and arduino['usbEnabled']
    assert not arduino['runtimeAccepted'] and len(arduino['sources']) == 57
    out = args.output.resolve();out.mkdir(parents=True, exist_ok=False)
    protected = {str(getattr(args, name).resolve()): sha(getattr(args, name)) for name in ('core', 'pio', 'sdk', 'arduino')}
    for group in ('inputs', 'artifacts', 'generated', 'upstream'):
        for filename, digest in arduino[group].items():
            assert sha(filename) == digest, filename
            protected[filename] = digest
    delta = {}
    allowed = {ROOT/name for name in ('core/CMakeLists.txt', 'core/src/mcu/lqemu/CheckedSam3xAdapter.cpp', 'core/test/core/mcu/CheckedSam3xPioClockTest.cpp')}
    for filename, digest in core['inputs'].items():
        path = Path(filename)
        if path.is_relative_to(ROOT/'extension'):
            continue  # later editor milestone has a separate acceptance record
        current = sha(path)
        if current != digest:
            assert path in allowed, filename
            delta[filename] = dict(previous=digest, current=current)
        else:
            protected[filename] = digest
    for group in ('protected', 'artifacts', 'generated', 'tools'):
        for filename, digest in core[group].items():
            current=sha(filename)
            if current!=digest:
                assert Path(filename) in allowed, filename
                delta[filename]=dict(previous=digest,current=current)
            else:
                protected[filename] = digest
    selected = subprocess.check_output(['git', 'ls-files', 'core/src', 'core/include', 'core/test', 'core/CMakeLists.txt',
        'engine/ip', 'engine/chips', 'engine/core', 'engine/cpu/include'], cwd=ROOT, text=True).splitlines()
    selected += ['core/test/core/mcu/CheckedSam3xArduinoBoundaryTest.cpp', 'engine/tests/fixtures/sam3x_arduino_sketch.cpp',
        'engine/integration/qemu-static/build_sam3x_arduino.py', 'engine/integration/qemu-static/probe_sam3x_arduino.cjs']
    inputs = {str(ROOT/name): sha(ROOT/name) for name in selected};inputs[str(Path(__file__).resolve())] = sha(__file__)
    env = dict(os.environ)
    for key in list(env):
        if key.startswith(('LASECSIMUL_LQEMU_', 'LASECSIMUL_TEST_', 'LQEMU_TEST_')):
            env.pop(key)
    env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'
    commands, runs, artifacts, tools = [], [], {}, {}

    def run(name, command, current=env, timeout=240):
        command = list(map(str, command));start = time.monotonic()
        result = subprocess.run(command, cwd=ROOT, env=current, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        log = out/(name+'.log');log.write_bytes(result.stdout)
        commands.append(dict(name=name, command=command, returncode=result.returncode, seconds=time.monotonic()-start,
            log=log.name, logSha256=sha(log), environment={k: v for k, v in current.items() if k.startswith('LASECSIMUL_LQEMU_')}))
        save(out/'commands.json', commands)
        assert result.returncode == 0, (name, result.stdout[-6000:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')

    targets = ['checked_sam3x_arduino_boundary_test', 'checked_sam3x_pio_clock_test', 'checked_sam3x_sdk_startup_test', 'checked_sam3x_ipc_test', 'checked_avr_ipc_test']
    if args.reuse_binaries:
        previous = json.loads(args.reuse_binaries.read_text(encoding='utf-8'));assert previous['passed'] and previous['smoke']
        for group in ('inputs', 'protected', 'artifacts', 'tools'):
            for filename, digest in previous[group].items():
                assert sha(filename) == digest, filename
                protected[filename] = digest
        protected[str(args.reuse_binaries.resolve())] = sha(args.reuse_binaries)
        build = Path(previous['build']);common = previous['commonObjects'];unchanged = previous['unchangedCommonObjects']
    else:
        original = (args.warm_build or Path(core['build'])).resolve()
        for path in original.rglob('*.obj'):
            protected[str(path)] = sha(path)
        for name in ('CMakeCache.txt', 'build.ninja', 'lqemu_checked_host.lib'):
            protected[str(original/name)] = sha(original/name)
        build = out/'build';shutil.copytree(original, build, copy_function=shutil.copy2)
        (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));(build/'CMakeCache.txt').write_bytes(b'')
        before = {str(path.relative_to(build)): sha(path) for path in (build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')}
        current = vc_environment();current['PATH'] = env['PATH']+';'+current['PATH'];cc = shutil.which('cl', path=current['PATH']);tools[cc] = sha(cc)
        run('configure', ['cmake', '-S', ROOT/'core', '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_C_COMPILER='+cc, '-DCMAKE_CXX_COMPILER='+cc,
            '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),
            '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
            '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)], current)
        run('build', ['cmake', '--build', build, '--target', 'checked_mcu_campaign', '--parallel', '2'], current, 600)
        common=len(before);unchanged=sum(sha(build/name)==digest for name,digest in before.items())
    provider, descriptor, firmware = map(Path, (core['provider'], sdk['descriptor'], arduino['elf']))
    assert sha(provider) == core['providerSha256'] == sdk['providerSha256']
    factors = ('0',) if args.smoke else ('1', '1.5', '2', '2.5', '3', '0')
    for factor in factors:
        for origin in ((0,) if args.smoke else (0, 123456789)):
            for idle in (('1',) if args.smoke else ('0', '1')):
                env['LASECSIMUL_LQEMU_IDLE_HORIZON'] = idle;name=f'boundary-{factor}-{origin}-idle{idle}'
                text = run(name, [build/'checked_sam3x_arduino_boundary_test.exe', provider, descriptor, firmware, factor, origin,
                    hex(arduino['symbols']['sam_arduino_state']), hex(arduino['symbols']['sam_arduino_initialized'])])
                assert text.count('ARDUINO BOUNDARY ') == 3 and 'ARDUINO EXPECTED REFUSAL epochs=3 USB=enabled first=PMC-PCER1-ID40 maps=retired boot=not-accepted' in text
                runs.append(dict(name=name, kind='expected-refusal', factor=factor, origin=origin, idle=idle, epochs=3, passed=True))
                save(out/'runs.json', runs)
    if not args.smoke:
        selections = [
            ('pio', pio, args.pio, lambda row: Path(row['command'][0]).name=='checked_sam3x_pio_clock_test.exe' and row['command'][5]=='0' and row['environment'].get('LASECSIMUL_LQEMU_IDLE_HORIZON')=='1', 'checked_sam3x_pio_clock_test.exe', ('SAM TRACE ',)),
            ('sdk', sdk, args.sdk, lambda row: row['name'].startswith('core-') and row['command'][4]=='0' and row['command'][5]=='0', 'checked_sam3x_sdk_startup_test.exe', ('SDK TRACE ', 'SDK STATE ')),
            ('ipc', core, args.core, lambda row: row['name'].startswith('ipc-switch-'), 'checked_sam3x_ipc_test.exe', ()),
            ('avr', pio, args.pio, lambda row: Path(row['command'][0]).name=='checked_avr_ipc_test.exe' and row['command'][-1]=='0', 'checked_avr_ipc_test.exe', ())]
        counts = {}
        for kind, reference, reference_path, select, exe, prefixes in selections:
            rows = [row for row in reference['commands'] if select(row)];counts[kind] = len(rows)
            for index, row in enumerate(rows):
                current=dict(env);current.update(row['environment']);name=f'{kind}-{index}'
                for filename in row['command'][1:4]:
                    inputs[filename] = sha(filename)
                text = run(name, [build/exe, *row['command'][1:]], current)
                old = reference_path.resolve().parent/row['log'];assert sha(old)==row['logSha256']
                if prefixes:
                    extract=lambda value: '\n'.join(line for line in value.splitlines() if line.startswith(prefixes))
                    assert extract(text)==extract(old.read_text(encoding='utf-8')), name
                else:
                    assert ('epochs=3' if kind=='ipc' else 'epochs=2') in text
                runs.append(dict(name=name, kind=kind, passed=True, traceEqual=bool(prefixes)))
        assert counts==dict(pio=12, sdk=8, ipc=2, avr=4), counts
    for target in targets:
        file=build/(target+'.exe');artifacts[str(file)]=sha(file)
    artifacts[str(build/'lqemu_checked_host.lib')]=sha(build/'lqemu_checked_host.lib')
    for filename,digest in {**inputs,**protected,**artifacts,**tools}.items():
        assert sha(filename)==digest,filename
    save(out/'report.json',dict(passed=True,smoke=args.smoke,inputs=inputs,protected=protected,artifacts=artifacts,tools=tools,
        commands=commands,runs=runs,build=str(build),sourceDelta=delta,commonObjects=common,unchangedCommonObjects=unchanged,
        providerSha256=core['providerSha256'],arduinoElfSha256=sha(firmware),runtimeAccepted=False,fullAuditComplete=False,
        expectedRefusalProcesses=len(factors)*(1 if args.smoke else 4),expectedRefusalEpochs=len(factors)*(3 if args.smoke else 12)))
    print(json.dumps(dict(passed=True,output=str(out),runtimeAccepted=False,processes=len(runs))))


if __name__=='__main__':
    main()
