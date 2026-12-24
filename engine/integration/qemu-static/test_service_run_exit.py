"""Verify that zero-unit native EXITs preserve service guest time and order.
Uses a test-only forwarding DLL; real service frontiers and bounded stalls
have separate checks. No native provider is rebuilt or promoted here.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('hosts', 'unpatched', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    report = json.loads(args.hosts.read_text())
    old = json.loads(args.unpatched.read_text())
    assert report['passed'] and report['planned'] and old['passed'] and old['planned']
    inputs = {}
    for source, value, current in ((args.hosts, report, True), (args.unpatched, old, False)):
        epoch_path = source.resolve().parent/'epoch.json'
        assert sha(epoch_path) == value['epochSha256']
        epoch = json.loads(epoch_path.read_text())
        for path, digest in epoch['inputs'].items():
            saved = Path(path) if current else source.resolve().parent/'own-sources'/(Path(path).relative_to(ROOT).as_posix()+'.txt')
            assert sha(saved) == digest, saved
            inputs[str(saved)] = digest
        for path, digest in {**epoch['external'], **value['executables']}.items():
            assert sha(path) == digest, path
            inputs[path] = digest
        inputs[str(source.resolve())] = sha(source)
        inputs[str(epoch_path)] = sha(epoch_path)
    for path in (Path(__file__).resolve(), ROOT/'engine/tests/service_run_exit_control.c'):
        inputs[str(path)] = sha(path)
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    commands, rows, controls = [], [], []
    env = vc_environment()
    env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    for key in list(env):
        if key.startswith(('LQEMU_TEST_', 'LASECSIMUL_TEST_')):
            env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational', LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='0')
    cc = shutil.which('cl', path=env['PATH'])
    inputs[cc] = sha(cc)

    def execute(name, command, local=env, timeout=60):
        command = [str(item) for item in command]
        started = time.monotonic()
        result = subprocess.run(command, cwd=ROOT, env=local, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, timeout=timeout)
        log = out/(name+'.log')
        log.write_bytes(result.stdout)
        commands.append(dict(name=name, command=command, returncode=result.returncode,
            seconds=time.monotonic()-started, log=log.name, logSha256=sha(log),
            environment={key: value for key, value in local.items() if key.startswith(('LQEMU_TEST_', 'LASECSIMUL_TEST_', 'LASECSIMUL_LQEMU_'))}))
        save(out/'commands.json', commands)
        assert result.returncode == 0, (name, result.stdout[-2200:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')

    shim = out/'exit-control.dll'
    exports = ['/EXPORT:'+name for name in ('lq_cpu_service_api', 'lq_cpu_service_time_api',
        'lq_cpu_service_sync_api', 'lq_cpu_idle_api', 'lq_cpu_clock_api')]
    execute('shim-build', [cc, '/nologo', '/std:c11', '/W4', '/WX', '/wd4191', '/D_CRT_SECURE_NO_WARNINGS', '/LD',
        '/I'+str(ROOT/'engine/cpu/include'), ROOT/'engine/tests/service_run_exit_control.c',
        '/Fo:'+str(out/'shim.obj'), '/Fe:'+str(shim), '/link', '/IMPLIB:'+str(out/'shim.lib'), *exports])
    baselines = {}

    def case(name, host, compiler, chip, mode, planned, control=0, burst=1, frontier=False, stall=False):
        seed = next(row for row in host['runs'] if row['label']=='idle-'+compiler+'-'+chip+'-0-'+mode)
        local = dict(env, LQEMU_TEST_REAL_PROVIDER=seed['command'][1],
            LQEMU_TEST_EXIT_CONTROL=str(control), LQEMU_TEST_EXIT_BURST=str(burst),
            LQEMU_TEST_EXIT_MODE='frontier' if frontier else 'exit',
            LASECSIMUL_LQEMU_IDLE_HORIZON='1' if planned else '0')
        if planned:
            local['LASECSIMUL_TEST_PLANNED_IDLE']='1'
        if stall:
            local['LASECSIMUL_TEST_EXPECT_NATIVE_STALL']='1'
        text = execute(name, [seed['command'][0], shim, *seed['command'][2:]], local)
        assert 'quarantined' not in text and 'shutdown failed' not in text, name
        match = re.search(r'SERVICE_IDLE cohorts=3 sessions=6 cyclesAccounted=1 mappingsReleased=1 terminalClosed=1 .* trace=(.+)', text)
        assert match, name
        expected = 3*burst if control else 0
        assert text.count('HOST_EXIT_CONTROL') == expected, (name, expected)
        stats = re.findall(r'HOST_EXIT_STATS core=(\d+) runs=(\d+) injected=(\d+) nativeZeroExits=(\d+) nativeFrontiers=(\d+)', text)
        assert len(stats) == 6, name
        if stall:
            assert text.count('HOST_EXIT_STALL bounded=1 core=0 noGuestUnits=1') == 3, name
            failed = re.findall(r'IDLE_CORE round=\d+ core=0 status=(-?\d+) cycles=(\d+) instructions=(\d+) rejoins=\d+ retries=(\d+)', text)
            assert len(failed) == 3 and all(int(status)<0 and cycles=='0' and instructions=='0' and retries=='16' for status, cycles, instructions, retries in failed), name
        return dict(name=name, compiler=compiler, chip=chip, mode=mode, planned=planned,
            control=control, burst=burst, frontier=frontier, stall=stall, trace=match.group(1).strip(),
            injected=expected, statistics=stats, log=name+'.log', logSha256=sha(out/(name+'.log')))

    # Native timer, external IRQ, cancellation and canceled timers, on both
    # CPU slots and clock grids. Baselines compare across idle and compilers.
    modes = ('systick', 'peer-systick', 'external', 'peer-external', 'cancel', 'timer-cancel')
    shapes = ((0,1), (1,1), (17,1), (3,1), (19,1), (1,3), (17,3))
    for compiler in ('gcc', 'msvc'):
        for chip in ('integer', 'fractional'):
            for mode in modes:
                for planned in (False, True):
                    for control, burst in shapes:
                        name=f'{compiler}-{chip}-{mode}-idle{int(planned)}-exit{control}-burst{burst}'
                        row = case(name, report, compiler, chip, mode, planned, control, burst)
                        key = (chip, mode)
                        assert baselines.setdefault(key, row['trace']) == row['trace'], name
                        row['same'] = True
                        rows.append(row)
                        save(out/'runs.json', rows)
    # A FRONTIER must yield to a peer, rather than entering the EXIT retry.
    # An unpatched host must fail the no-guest-unit-exit invariance oracle.
    for compiler in ('gcc', 'msvc'):
        for chip in ('integer', 'fractional'):
            for planned in (False, True):
                frontier_rows = [case(f'frontier-{compiler}-{chip}-{int(planned)}-{control}', report,
                    compiler, chip, 'systick', planned, control, frontier=True) for control in (1,17)]
                assert any(row['trace'] != baselines[(chip, 'systick')] for row in frontier_rows)
                controls.extend(dict(**row, detected=True, kind='frontier-yields') for row in frontier_rows)
                before = case(f'unpatched-{compiler}-{chip}-{int(planned)}-baseline', old, compiler, chip, 'systick', planned)
                old_rows = [case(f'unpatched-{compiler}-{chip}-{int(planned)}-{control}', old,
                    compiler, chip, 'systick', planned, control) for control in (1,17)]
                assert any(row['trace'] != before['trace'] for row in old_rows)
                controls.append(dict(kind='unpatched-reorders', detected=True, baseline=before, cases=old_rows))
                bounded = case(f'bounded-{compiler}-{chip}-{int(planned)}', report,
                    compiler, chip, 'systick', planned, 1, burst=17, stall=True)
                controls.append(dict(**bounded, detected=True, kind='bounded-stall-retired'))
                save(out/'controls.json', controls)
    for path, digest in inputs.items():
        assert sha(path) == digest, path
    save(out/'report.json', dict(passed=True,
        scope='real native ARM service, zero-unit host EXIT invariance, frontier yield, bounded refusal with retirement; finite Core clock/IRQ contract only',
        inputs=inputs, artifacts={str(shim):sha(shim)}, commands=commands, runs=rows, controls=controls,
        exitProcesses=len(rows), firmwareSessions=6*len(rows),
        frontierCases=16, unpatchedReorderingGroups=8, boundedStallCases=8,
        maximumConsecutiveZeroUnits=16, testOnlyForwardingProvider=True, nativeProviderRebuilt=False))
    print(json.dumps(dict(passed=True, exitProcesses=len(rows), controls=len(controls), output=str(out))))


if __name__ == '__main__':
    main()
