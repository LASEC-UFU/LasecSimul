# SPDX-License-Identifier: GPL-3.0-or-later
"""Regress the discrete-admission Scheduler in the unchanged continuous editor path."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:
        raise SystemExit('Run without Python -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('editor', 'core', 'native', 'reference', 'tests', 'compilation', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args(); output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    editor = args.editor.resolve(); native_root = args.native.resolve(); tests = args.tests.resolve()
    core = json.loads(args.core.read_text())
    native = json.loads(args.native.read_text())
    corpus = json.loads((args.reference/'corpus/report.json').read_text())
    assert core['passed'] and native['passed'] and corpus['passed']
    inputs = {}; commands = []; histories = []
    compilation = json.loads(args.compilation.read_text())
    assert compilation['passed'] and compilation['returncode']==0
    for group in ('inputs', 'outputs'):
        for file, digest in compilation[group].items():
            assert sha(file)==digest, file
    assert sha(compilation['log'])==compilation['logSha256']

    def bind(file, expected=None):
        file = Path(file).resolve(); digest = sha(file)
        if expected is not None:
            assert digest == expected, file
        inputs[str(file)] = digest
        return str(file)

    for group in ('inputs', 'protected', 'artifacts'):
        for file, digest in core[group].items():
            path = Path(file).resolve()
            if sha(path) != digest:
                assert path in {ROOT/'engine/tests/core_io_admission.cpp', ROOT/'engine/tests/core_scheduler_io_admission.cpp'}, file
                path = args.core.parent/path.name
            bind(path, digest)
    for file in (args.core, args.native, args.reference/'corpus/report.json', Path(__file__).resolve(), args.compilation):
        bind(file)
    bind(native['provider'], native['providerSha256'])
    hal = next(row for row in corpus['commands'] if row['name']=='hal-f411-hal-1-0')['command'][3]
    hal = bind(hal, corpus['protected'][str(Path(hal).resolve())])
    env = dict(os.environ); env['NODE_PATH'] = str(ROOT/'extension/node_modules')
    env['PATH'] = str(Path(native['sdkRoot'])/'bin')+';'+env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'
    env['LASECSIMUL_LQEMU_DISCRETE_ADMISSION'] = '0'
    for key, value in dict(CORE=core['core'], PROVIDER=native['provider'], DESCRIPTOR=editor/'f411.lqchip',
        FIRMWARE=editor/'echo-v2.elf', BAD_DESCRIPTOR=editor/'f401.lqchip', MISMATCH_DESCRIPTOR=editor/'mismatched-name.lqchip',
        BAD_MEMORY_DESCRIPTOR=editor/'bad-memory.lqchip', HAL_FIRMWARE=hal).items():
        env['LQEMU_F411_EDITOR_'+key] = bind(value)
    script = tests/'src/mcu/checkedF411Editor.realCore.test.js'
    assert script in {Path(file).resolve() for file in compilation['outputs']}
    for file in tests.rglob('*'):
        if file.is_file():
            bind(file)
    for file in (ROOT/'extension/src').rglob('*.ts'):
        bind(file)
    for file in (ROOT/'engine/tests/fixtures/f411_hal/main.c', ROOT/'engine/tests/fixtures/st_f411_editor.S',
                 ROOT/'extension/tsconfig.test.json', ROOT/'extension/package.json', ROOT/'extension/node_modules/typescript/bin/tsc'):
        bind(file)
    node = bind(shutil.which('node'))

    def run(name, negative=False):
        log = output/(name+'.log'); argv = [node, str(script)]
        with log.open('wb') as stream:
            result = subprocess.run(argv, cwd=ROOT/'extension', env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=180)
        commands.append(dict(name=name, command=argv, cwd=str(ROOT/'extension'), returncode=result.returncode,
            environment={key:value for key,value in env.items() if key.startswith(('LQEMU_', 'LASECSIMUL_'))},
            log=log.name, logSha256=sha(log), expectedFailure=negative))
        save(output/'commands.json', commands)
        body = log.read_text(encoding='utf-8', errors='replace')
        if negative:
            assert result.returncode != 0 and 'AssertionError' in body and '+ []' in body and 'F411 EDITOR passed=1' not in body, body[-3000:]
        else:
            assert not result.returncode, body[-3000:]
            assert 'F411 EDITOR passed=1 epochs=4 HAL=2' in body and 'GPIO=8 shutdown=clean' in body
            assert 'shutdown failed' not in body and 'quarantined' not in body
        print(name+' passed', flush=True)

    rates = ('0', '1', '1.5', '2', '2.5', '3', 'switch')
    for rate in rates:
        env['LQEMU_F411_EDITOR_RATE'] = rate
        history = output/('history-'+rate+'.json')
        env['LQEMU_F411_EDITOR_HISTORY_OUT'] = str(history)
        run('hal-'+rate)
        data = json.loads(history.read_text()); assert data['epochs']==4 and len(data['histories'])==2
        histories.append(data)
    digital = {row['sha256'] for run_data in histories for row in run_data['histories']}
    analog = {row['analogSha256'] for run_data in histories for row in run_data['histories']}
    assert digital == {'625bcde5804e805ec303a589aac5d2ee8a04a0050e50bd7a9feff73be70209ef'}
    assert analog == {'c39424c366887b34a22926ff5c38582af041755dca5d87c839fbdece44c36f62'}
    assert all(row['rows']==row['analogRows']==601 for data in histories for row in data['histories'])
    env['LQEMU_F411_EDITOR_RATE'] = '0'
    env['LQEMU_F411_EDITOR_HAL_FIRMWARE'] = env['LQEMU_F411_EDITOR_FIRMWARE']
    env['LQEMU_F411_EDITOR_HISTORY_OUT'] = str(output/'negative-history.json')
    run('gpio-instead-of-hal', negative=True)
    assert not (output/'negative-history.json').exists()
    for file, digest in inputs.items():
        assert sha(file)==digest, file
    artifacts = {str(file):sha(file) for file in output.iterdir() if file.is_file()}
    save(output/'report.json', dict(passed=True, inputs=inputs, artifacts=artifacts, commands=commands, histories=histories,
        requestedRates=rates, editorEpochs=28, halEpochs=14, gpioEpochs=14, digitalRows=8414, analogRowsPerChannel=8414,
        digitalHistorySha256=next(iter(digital)), analogHistorySha256=next(iter(analog)), negativeControls=1,
        realApplicationEntrypoint=True, vscodeSurfaceMocked=True, nativeProviderReused=True, coreObjectsReused=True, admissionEnabled=False, coreSchedulerIntegrated=False,
        compiledTestsReused=True, typescriptCompilationReport=str(args.compilation.resolve()),
        throughputMeasured=False, clockRegisterReadByIpc=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, epochs=28, identicalHistories=14, output=str(output))))


if __name__ == '__main__':
    main()
