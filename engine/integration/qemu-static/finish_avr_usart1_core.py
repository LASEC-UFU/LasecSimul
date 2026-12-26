"""Finish USART1 after correcting only the Timer1 test's module count.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime, timezone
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
        raise SystemExit('Run without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for n in ('base', 'reference', 'engine-reference', 'output'):
        p.add_argument('--'+n, type=Path, required=True)
    a = p.parse_args()
    base, out = a.base.resolve(), a.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    inputs, protected, artifacts, commands, runs = {}, {}, {}, [], []
    changed = Path('core/test/core/mcu/CheckedAvrTimer1ContractTest.cpp')
    for f in (base/'source').rglob('*'):
        if not f.is_file():
            continue
        relative = f.relative_to(base/'source')
        current = ROOT/relative
        if relative == changed:
            assert f.read_bytes().count(b'u4?14u:11u') == 1
            assert f.read_bytes().replace(b'u4?14u:11u', b'u4?15u:11u') == current.read_bytes()
        else:
            assert sha(f) == sha(current), relative
        protected[str(f)] = sha(f)
        inputs[str(current)] = sha(current)
        target = out/'source'/relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(current, target)
    inputs[str(Path(__file__).resolve())] = sha(__file__)
    target = out/'source'/Path(__file__).relative_to(ROOT)
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(__file__, target)

    def load(f):
        f = f.resolve()
        protected[str(f)] = sha(f)
        return json.loads(f.read_text(encoding='utf-8'))

    old, engine = load(a.reference), load(a.engine_reference)
    checkpoints = load(base/'builds.json')
    previous = load(base/'commands.json')
    previous_runs = load(base/'runs.json')
    inherited = [r for r in previous_runs if not r['name'].startswith('regression-')]
    assert len(inherited) == 232 and all(r['passed'] for r in inherited)
    runs.extend(inherited)
    for c in previous:
        assert sha(base/c['log']) == c['logSha256']
        if c['name'].startswith('regression-'):
            continue
        assert c['returncode'] == c['expected']
        commands.append(c)
        shutil.copy2(base/c['log'], out/c['log'])
    controls = load(base/'controls/report.json')
    assert controls['passed'] and controls['controls'] == 52
    for group in ('inputs', 'tools', 'artifacts'):
        for f, h in controls[group].items():
            assert sha(f) == h
            protected[f] = h
    providers, executables = {}, {}
    for compiler, state in checkpoints.items():
        for f, h in state['objects'].items():
            assert sha(f) == h
            protected[f] = h
        providers[compiler] = Path(state['engine'])/'lqemu-cpu-avr.dll'
        for f in (*Path(state['engine']).glob('*.exe'), providers[compiler], *Path(state['core']).glob('*.exe')):
            artifacts[str(f)] = sha(f)
        executables[compiler] = {f.name:f for f in Path(state['core']).glob('*.exe')}
    prefix = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'
    env = dict(os.environ)
    for k in list(env):
        if k.startswith(('LQEMU_', 'LASECSIMUL_LQEMU_', 'LASECSIMUL_TEST_')):
            env.pop(k)
    env['PATH'] = prefix+env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'

    def run(name, cmd, current=None):
        current = current or env
        cmd = list(map(str, cmd))
        cmd[0] = shutil.which(cmd[0], path=current['PATH']) or cmd[0]
        log = out/(name+'.log')
        started, wall = datetime.now(timezone.utc).isoformat(), time.perf_counter()
        with log.open('wb') as stream:
            result = subprocess.run(cmd, cwd=ROOT, env=current, stdout=stream, stderr=subprocess.STDOUT, timeout=600)
        commands.append(dict(name=name, command=cmd, expected=0, returncode=result.returncode,
            log=log.name, logSha256=sha(log), startedUtc=started, elapsedSeconds=time.perf_counter()-wall))
        save(out/'commands.json', commands)
        assert not result.returncode, (name, log.read_text(errors='replace')[-3000:])
        return log.read_text(encoding='utf-8', errors='replace')

    for compiler, state in checkpoints.items():
        current = vc_environment() if compiler == 'msvc' else dict(env)
        current['PATH'] = prefix+current['PATH']
        build = out/(compiler+'-contract')
        shutil.copytree(state['core'], build, copy_function=shutil.copy2)
        (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'))
        (build/'CMakeCache.txt').write_bytes(b'')
        cmd = next(c['command'] for c in previous if c['name'] == compiler+'-core-configure').copy()
        cmd[cmd.index('-B')+1] = str(build)
        run(compiler+'-contract-configure', cmd, current)
        run(compiler+'-contract-build', ['cmake', '--build', build, '--target', 'checked_avr_timer1_contract_test', '--parallel', 2], current)
        host = 'liblqemu_checked_host.a' if compiler == 'gcc' else 'lqemu_checked_host.lib'
        assert sha(build/host) == sha(Path(state['core'])/host)
        exe = build/'checked_avr_timer1_contract_test.exe'
        executables[compiler][exe.name] = exe
        artifacts[str(exe)] = sha(exe)
        artifacts[str(build/host)] = sha(build/host)
        artifacts[str(build/'compile_commands.json')] = sha(build/'compile_commands.json')
        for f in build.rglob('*.obj'):
            artifacts[str(f)] = sha(f)
    prior = {c['name']:c for c in old['commands']}
    selected, skipped = set(), []
    for row in old['runs']:
        cmd = prior[row['name']]['command'].copy()
        compiler = next((c for c in checkpoints if Path(cmd[0]).parent.resolve() == Path(old['builds'][c]['path']).resolve()), None)
        if compiler is None:
            continue
        native = next(c for c in providers if Path(cmd[1]).resolve() == Path(engine['builds'][c]['path']).resolve()/'engine/lqemu-cpu-avr.dll')
        key = (compiler, row['kind'], cmd[2], cmd[3] if row['kind'] == 'adc32u4' else '')
        if native != compiler or key in selected:
            skipped.append(row['name'])
            continue
        selected.add(key)
        for f in cmd[2:4]:
            assert sha(f) == old['protected'].get(f, old['artifacts'].get(f))
            protected[f] = sha(f)
        cmd[0], cmd[1] = executables[compiler][Path(cmd[0]).name], providers[native]
        name = 'regression-'+row['name']
        body = run(name, cmd)
        if row.get('epochs'):
            assert 'epochs=2' in body
        runs.append(dict(name=name, kind='regression-'+row['kind'], epochs=row.get('epochs', 0), passed=True))
        save(out/'runs.json', runs)
    assert len(runs) == 334
    for group in (inputs, protected, artifacts):
        for f, h in group.items():
            assert sha(f) == h, f
    save(out/'builds.json', checkpoints)
    save(out/'report.json', dict(passed=True, inputs=inputs, protected=protected, artifacts=artifacts, commands=commands,
        runs=runs, builds=checkpoints, epochs=sum(r['epochs'] for r in runs), compilerJobs=2, testsSequential=True,
        negativeControls=52, controlsReport=str(base/'controls/report.json'), fullRegressionMatrix=False,
        skippedHistoricalRegressions=skipped, inheritedSerialExecutions=232, newRegressionExecutions=102,
        onlySourceDelta=str(changed), coreHostArchivesUnchanged=True, frameworkStartupAccepted=False,
        correctedContractExecutables={c:str(ex['checked_avr_timer1_contract_test.exe']) for c,ex in executables.items()},
        physicalTimingCertified=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, circuits=len(runs), epochs=sum(r['epochs'] for r in runs))))


if __name__ == '__main__':
    main()
