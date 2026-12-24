"""SAM editor/persistence/firmware flow against immutable Core, plus AVR and browser.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('core', 'sdk', 'baseline', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--smoke', action='store_true')
    args = parser.parse_args()
    core = json.loads(args.core.read_text(encoding='utf-8'))
    sdk = json.loads(args.sdk.read_text(encoding='utf-8'))
    baseline = json.loads(args.baseline.read_text(encoding='utf-8'))
    assert core['passed'] and not core['smoke'] and sdk['passed'] and baseline['passed']
    delta = {}
    for group in ('inputs', 'protected', 'artifacts', 'generated', 'tools'):
        for filename, digest in core[group].items():
            current = sha(filename)
            if current != digest:
                source = Path(filename).resolve()
                assert source.is_relative_to(ROOT/'extension'), filename
                delta[filename] = dict(previous=digest, current=current)
    assert core['providerSha256'] == sdk['providerSha256'] and sha(core['sdkFirmware']) == core['sdkFirmwareSha256']
    out = args.output.resolve();out.mkdir(parents=True, exist_ok=False)
    protected = {str(p.resolve()): sha(p) for p in (args.core, args.sdk, args.baseline)}
    for group in ('protected', 'artifacts', 'generated', 'tools'):
        protected.update(core[group])
    # Core/engine sources and all accepted binaries remain byte-identical.
    protected.update({name: digest for name, digest in core['inputs'].items() if not Path(name).is_relative_to(ROOT/'extension')})
    selected = subprocess.check_output(['git', 'ls-files', 'extension/src', 'extension/test', 'test/fixtures/projects', 'extension/package.json',
        'extension/package-lock.json', 'extension/tsconfig.json', 'extension/tsconfig.test.json', 'extension/tsconfig.webview.json'], cwd=ROOT, text=True).splitlines()
    selected = [name for name in selected if Path(name).suffix.lower() in ('.ts', '.js', '.cjs', '.json', '.css', '.lsproj')]
    selected += ['extension/src/mcu/checkedSam3xEditor.realCore.test.ts', 'extension/test/e2e/checked-sam3x-browser.cjs']
    inputs = {str(ROOT/name): sha(ROOT/name) for name in selected}
    inputs[str(Path(__file__).resolve())] = sha(__file__)
    host = Path(core['build'])/'checked_sam3x_ipc_test.exe'
    assert sha(host) == core['artifacts'][str(host)]
    provider, descriptor, firmware = map(Path, (core['provider'], sdk['descriptor'], sdk['elf']))
    env = dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_', 'LASECSIMUL_TEST_', 'LASECSIMUL_LQEMU_')):
            env.pop(key)
    env.update(NODE_PATH=str(ROOT/'extension/node_modules'), LASECSIMUL_LQEMU_CLOCK='rational')
    node = Path(shutil.which('node'));tools = {str(node): sha(node)}
    tsc = ROOT/'extension/node_modules/typescript/bin/tsc';tools[str(tsc)] = sha(tsc)
    for file in (tsc.parent.parent/'lib').glob('*.js'):
        tools[str(file)] = sha(file)
    commands, runs, artifacts = [], [], {}

    def run(name, command, current=env, timeout=180):
        command = list(map(str, command));start = time.monotonic()
        result = subprocess.run(command, cwd=ROOT/'extension', env=current, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        log = out/(name+'.log');log.write_bytes(result.stdout)
        commands.append(dict(name=name, command=command, returncode=result.returncode, seconds=time.monotonic()-start,
            log=log.name, logSha256=sha(log), environment={k: v for k, v in current.items() if k.startswith(('LQEMU_', 'LASECSIMUL_LQEMU_'))}))
        save(out/'commands.json', commands)
        assert not result.returncode, (name, result.stdout[-6000:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')

    ts, webview = out/'ts', out/'webview'
    run('typescript', [node, tsc, '-p', ROOT/'extension/tsconfig.test.json', '--outDir', ts, '--pretty', 'false'])
    run('webview', [node, tsc, '-p', ROOT/'extension/tsconfig.webview.json', '--outDir', webview, '--pretty', 'false'])
    for target in ('src/ipc/CoreClient.test.js', 'src/mcu/checkedMcuInsertion.test.js', 'src/project/checkedMcuProject.test.js',
            'test/project/ProjectSerializer.test.js', 'src/mcu/checkedMcuFirmware.test.js'):
        run('unit-'+Path(target).stem, [node, ts/target])
    factors = ('0',) if args.smoke else ('1', '1.5', '2', '2.5', '3', '0', 'switch')
    states = {}
    sam_env = dict(env, LQEMU_SAM_REAL_HOST=str(host), LQEMU_SAM_REAL_PROVIDER=str(provider),
        LQEMU_SAM_REAL_DESCRIPTOR=str(descriptor), LQEMU_SAM_REAL_FIRMWARE=str(firmware))
    for factor in factors:
        for idle in (('1',) if args.smoke else ('0', '1')):
            name = f'sam-{factor}-idle{idle}';state = out/(name+'-state.json')
            sam_env.update(LQEMU_SAM_EDITOR_RATE=factor, LQEMU_SAM_EDITOR_STATE_OUT=str(state), LASECSIMUL_LQEMU_IDLE_HORIZON=idle)
            text = run(name, [node, ts/'src/mcu/checkedSam3xEditor.realCore.test.js'], sam_env, 240)
            assert f'SAM EDITOR passed=1 epochs=2 rate={factor} pins=103 SDK=upstream moved=1 restart=fresh cache=per-execution changes=refused shutdown=clean' in text
            runs.append(dict(name=name, kind='sam', factor=factor, idle=idle, epochs=2, passed=True))
            artifacts[str(state)] = sha(state);states['sam'] = state
            save(out/'runs.json', runs)
    avr = [row for row in baseline['commands'] if Path(row['command'][0]).name == 'checked_avr_ipc_test.exe']
    if not args.smoke:
        for model in ('atmega328p', 'atmega32u4'):
            reference = next(row for row in avr if Path(row['command'][2]).stem == model)
            files = reference['command'][1:4]
            for filename in files:
                assert sha(filename) == baseline['inputs'][filename]
                protected[filename] = sha(filename)
            avr_env = dict(env, LQEMU_AVR_REAL_HOST=str(host), LQEMU_AVR_REAL_PROVIDER=files[0],
                LQEMU_AVR_REAL_DESCRIPTOR=files[1], LQEMU_AVR_REAL_FIRMWARE=files[2])
            for factor in factors:
                name = f'{model}-{factor}';state = out/(name+'-state.json')
                avr_env.update(LQEMU_AVR_REAL_RATE=factor, LQEMU_AVR_REAL_STATE_OUT=str(state))
                text = run(name, [node, ts/'src/mcu/checkedMcuFirmware.realCore.test.js'], avr_env, 180)
                assert f'Checked editor/native Core: epochs=2 rate={factor}' in text and 'shutdown=clean' in text
                runs.append(dict(name=name, kind=model, factor=factor, epochs=2, passed=True))
                artifacts[str(state)] = sha(state);states[model] = state
                save(out/'runs.json', runs)
    browser_reports = {}
    for model, state in states.items():
        target = out/('browser-'+model)
        text = run('browser-'+model, [node, ROOT/'extension/test/e2e/checked-sam3x-browser.cjs', ts, webview, state, target], timeout=180)
        assert 'CHECKED BROWSER passed=1' in text
        browser_report = json.loads((target/'report.json').read_text(encoding='utf-8'));assert browser_report['passed']
        if browser_report['browserSha256']:
            tools[browser_report['browser']] = browser_report['browserSha256']
        for key in ('inputs', 'artifacts'):
            artifacts.update(browser_report[key])
        artifacts[str(target/'report.json')] = sha(target/'report.json')
        browser_reports[model] = browser_report
    for folder in (ts, webview):
        for file in folder.rglob('*.js'):
            artifacts[str(file)] = sha(file)
    for name, digest in {**protected, **inputs, **tools, **artifacts}.items():
        assert sha(name) == digest, name
    save(out/'report.json', dict(passed=True, smoke=args.smoke, inputs=inputs, protected=protected, tools=tools, artifacts=artifacts,
        commands=commands, runs=runs, sourceDelta=delta, coreHost=str(host), coreHostReused=True,
        providerSha256=core['providerSha256'], firmwareSha256=sha(firmware), samProcesses=len(factors)*(1 if args.smoke else 2),
        avrProcesses=0 if args.smoke else len(factors)*2, browserReports=browser_reports,
        noCppCompilation=True, fullDueBoardAccepted=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, output=str(out), processes=len(runs), epochs=sum(row['epochs'] for row in runs))))


if __name__ == '__main__':
    main()
