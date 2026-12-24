"""Builtin SAM creation/inspection, current-Core SDK boot and real TS client.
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
from test_service_api import ROOT, NATIVE, sha, save, vc_environment
from test_context_retirement import verify as verify_native


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'sdk', 'baseline', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--smoke', action='store_true')
    args = parser.parse_args()
    native = json.loads(args.native.read_text(encoding='utf-8'))
    sdk = json.loads(args.sdk.read_text(encoding='utf-8'))
    baseline = json.loads(args.baseline.read_text(encoding='utf-8'))
    assert native['passed'] and sdk['passed'] and baseline['passed'] and sdk['processes'] == 52
    verify_native(native)
    assert sdk['providerSha256'] == native['providerSha256']
    out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    allowed = {ROOT/name for name in ('core/CMakeLists.txt', 'core/src/app/CoreApplication.cpp',
        'core/src/mcu/lqemu/CheckedMcuFactory.cpp', 'core/src/mcu/lqemu/CheckedMcuFactory.hpp')}
    delta = {}; protected = {str(args.sdk.resolve()): sha(args.sdk), str(args.baseline.resolve()): sha(args.baseline)}
    for group in ('protected', 'artifacts', 'generated', 'upstream'):
        for path, digest in sdk[group].items():
            current = sha(path)
            if current != digest:
                assert Path(path).resolve() in allowed, path
                delta[path] = dict(previous=digest, current=current)
            else:
                protected[path] = digest
    for path, digest in sdk['inputs'].items():
        current = sha(path)
        if current != digest:
            assert Path(path).resolve() in allowed, path
            delta[path] = dict(previous=digest, current=current)
    selected = subprocess.check_output(['git', 'ls-files', 'core/src', 'core/include', 'core/test', 'core/CMakeLists.txt',
        'engine/ip', 'engine/chips', 'engine/core', 'engine/cpu/include', 'extension/src', 'extension/test',
        'extension/tsconfig.json', 'extension/tsconfig.test.json', 'extension/package.json', 'extension/package-lock.json'], cwd=ROOT, text=True).splitlines()
    selected += ['core/test/core/mcu/CheckedSam3xIpcTest.cpp', 'extension/src/mcu/checkedSam3x.realCore.test.ts']
    inputs = {str(ROOT/name): sha(ROOT/name) for name in selected}
    for path in (args.native.resolve(), args.sdk.resolve(), args.baseline.resolve(), Path(__file__).resolve()):
        inputs[str(path)] = sha(path)
    packet = args.native.resolve().parent.parent/'packet'
    for name in NATIVE:
        assert sha(ROOT/name) == sha(packet/'fs/project'/name)
        inputs[str(ROOT/name)] = sha(ROOT/name)
    provider, descriptor, elf = map(Path, (native['provider'], sdk['descriptor'], sdk['elf']))
    artifacts, generated, tools, commands, runs = {}, {}, {}, [], []
    env = dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_TEST_', 'LASECSIMUL_TEST_', 'LASECSIMUL_LQEMU_')):
            env.pop(key)
    env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'
    env['NODE_PATH'] = str(ROOT/'extension/node_modules')

    def run(name, command, current=env, timeout=180):
        command = list(map(str, command)); start = time.monotonic()
        result = subprocess.run(command, cwd=ROOT, env=current, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        log = out/(name+'.log'); log.write_bytes(result.stdout)
        commands.append(dict(name=name, command=command, returncode=result.returncode, seconds=time.monotonic()-start,
            log=log.name, logSha256=sha(log), environment={k: v for k, v in current.items() if k.startswith(('LASECSIMUL_LQEMU_', 'LQEMU_SAM_REAL_'))}))
        save(out/'commands.json', commands)
        assert not result.returncode, (name, result.stdout[-4500:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')

    node = Path(shutil.which('node', path=env['PATH'])); tools[str(node)] = sha(node)
    tsc = ROOT/'extension/node_modules/typescript/bin/tsc'
    for path in (ROOT/'extension/node_modules/typescript/lib').glob('*'):
        if path.is_file() and path.suffix in ('.js', '.json'):
            tools[str(path)] = sha(path)
    tools[str(tsc)] = sha(tsc)
    # Compilation phases are sequential: one TypeScript compiler, then at most
    # two C/C++ jobs. Native provider/SDK firmware are reused by verified hash.
    ts = out/'ts'
    run('typescript', [node, tsc, '-p', ROOT/'extension/tsconfig.test.json', '--outDir', ts, '--pretty', 'false'], timeout=180)
    text = run('client-unit', [node, ts/'src/ipc/CoreClient.test.js'])
    assert 'FAIL' not in text
    original = Path(sdk['build']).resolve()
    for path in original.rglob('*.obj'):
        protected[str(path)] = sha(path)
    for name in ('CMakeCache.txt', 'build.ninja', 'lqemu_checked_host.lib'):
        protected[str(original/name)] = sha(original/name)
    build = out/'build'; shutil.copytree(original, build, copy_function=shutil.copy2)
    (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'))
    (build/'CMakeCache.txt').write_bytes(b'')
    before = {str(p.relative_to(build)): sha(p) for p in (build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')}
    current = vc_environment(); current['PATH'] = env['PATH']+';'+current['PATH']
    cc = shutil.which('cl', path=current['PATH']); tools[cc] = sha(cc)
    targets = ['checked_sam3x_ipc_test'] if args.smoke else ['checked_sam3x_ipc_test', 'checked_sam3x_sdk_startup_test', 'checked_avr_ipc_test']
    run('configure', ['cmake', '-S', ROOT/'core', '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
        '-DCMAKE_C_COMPILER='+cc, '-DCMAKE_CXX_COMPILER='+cc,
        '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),
        '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
        '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)], current)
    run('build', ['cmake', '--build', build, '--target', 'checked_mcu_campaign', '--parallel', '2'], current, 600)
    factors = ('0',) if args.smoke else ('1', '1.5', '2', '2.5', '3', '0', 'switch')
    for factor in factors:
        for idle in (('1',) if args.smoke else ('0', '1')):
            env['LASECSIMUL_LQEMU_IDLE_HORIZON'] = idle
            name = f'ipc-{factor}-idle{idle}'
            text = run(name, [build/'checked_sam3x_ipc_test.exe', provider, descriptor, elf, factor], timeout=240)
            assert 'SAM ordinary IPC profile=sam3x-pio-clock pins=103 refused=6 epochs=3 SDK=upstream feedback=electrical' in text
            assert text.count('SAM IPC EPOCH ') == 3 and 'shutdown failed' not in text
            runs.append(dict(name=name, kind='ipc', epochs=3, factor=factor, idle=idle, passed=True, log=name+'.log', logSha256=sha(out/(name+'.log'))))
            save(out/'runs.json', runs)
    if not args.smoke:
        for row in sdk['commands']:
            if not row['name'].startswith('core-'):
                continue
            env.update(row['environment']); name='sdk-'+row['name']
            text = run(name, [build/'checked_sam3x_sdk_startup_test.exe', *row['command'][1:]], timeout=240)
            old = args.sdk.resolve().parent/row['log']; assert sha(old) == row['logSha256']
            extract = lambda value: '\n'.join(line for line in value.splitlines() if line.startswith(('SDK TRACE ', 'SDK STATE ')))
            assert extract(text) == extract(old.read_text(encoding='utf-8')), name
            runs.append(dict(name=name, kind='sdk-regression', passed=True, traceEqual=True, log=name+'.log', logSha256=sha(out/(name+'.log'))))
        env.pop('LASECSIMUL_LQEMU_IDLE_HORIZON', None)
        avr_rows = [row for row in baseline['commands'] if Path(row['command'][0]).name=='checked_avr_ipc_test.exe']
        assert len(avr_rows) == 16
        for index, row in enumerate(avr_rows):
            for name in row['command'][1:4]:
                inputs[name] = sha(name)
            name = 'avr-regression-'+str(index)
            text = run(name, [build/'checked_avr_ipc_test.exe', *row['command'][1:]], timeout=90)
            assert 'AVR ordinary IPC:' in text and 'epochs=2' in text and 'dll=unloaded' in text
            runs.append(dict(name=name, kind='avr-regression', epochs=2, passed=True, log=name+'.log', logSha256=sha(out/(name+'.log'))))
    env.update(LQEMU_SAM_REAL_HOST=str(build/'checked_sam3x_ipc_test.exe'), LQEMU_SAM_REAL_PROVIDER=str(provider),
        LQEMU_SAM_REAL_DESCRIPTOR=str(descriptor), LQEMU_SAM_REAL_FIRMWARE=str(elf))
    text = run('sdk-live', [node, ts/'src/mcu/checkedSam3x.realCore.test.js'], timeout=240)
    assert 'SAM SDK LIVE passed=1 epochs=3 profile=sam3x-pio-clock SDK=upstream IRQ=external rates=1,3,0' in text
    for target in targets:
        path = build/(target+'.exe'); artifacts[str(path)] = sha(path)
    artifacts[str(build/'lqemu_checked_host.lib')] = sha(build/'lqemu_checked_host.lib')
    for path in ts.rglob('*.js'):
        artifacts[str(path)] = sha(path)
    verify_native(native)
    for path, digest in {**inputs, **protected, **artifacts, **generated, **tools}.items():
        assert sha(path) == digest, path
    save(out/'report.json', dict(passed=True, smoke=args.smoke, inputs=inputs, protected=protected, artifacts=artifacts,
        generated=generated, tools=tools, commands=commands, runs=runs, build=str(build), sourceDelta=delta,
        commonObjects=len(before), unchangedCommonObjects=sum(sha(build/name)==digest for name,digest in before.items()),
        provider=str(provider), providerSha256=native['providerSha256'], sdkFirmware=str(elf), sdkFirmwareSha256=sha(elf),
        ipcProcesses=len(factors)*(1 if args.smoke else 2), ipcEpochs=len(factors)*(1 if args.smoke else 2)*3,
        sdkRegressionProcesses=0 if args.smoke else 52, avrRegressionProcesses=0 if args.smoke else 16,
        liveTypeScriptEpochs=3, uiPaletteAccepted=False, projectSamPersistenceAccepted=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, output=str(out), ipcProcesses=len(factors)*(1 if args.smoke else 2))))


if __name__ == '__main__':
    main()
