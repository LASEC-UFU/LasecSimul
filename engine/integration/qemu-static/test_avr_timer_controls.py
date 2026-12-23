"""Reject Timer0 epoch/phase/causality defects against the actual Core graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('baseline', 'output', 'eigen', 'json'):
        parser.add_argument('--' + name, type=Path, required=True)
    a = parser.parse_args()
    base, out = a.baseline.resolve(), a.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    report = json.loads((base / 'report.json').read_text(encoding='utf-8'))
    assert report['passed'] and report['compiler'] == 'msvc' and report['timerEpochs']
    for group in ('inputs', 'external', 'artifacts', 'tools', 'protected'):
        for p, digest in report[group].items():
            assert sha(p) == digest, p
    build = Path(report['build'])
    objects = sorted((build / 'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'))
    assert len(objects) > 50
    archive = build / 'lqemu_checked_host.lib'
    assert archive.is_file()
    adapter = ROOT / 'core/src/mcu/lqemu/CheckedAvrGpioAdapter.cpp'
    runtime = ROOT / 'core/src/mcu/lqemu/McuComponentChecked.cpp'
    test = ROOT / 'core/test/core/mcu/CheckedAvrTimerTest.cpp'
    bindings = {str(p): sha(p) for p in [adapter, runtime, test, archive, base / 'report.json', Path(__file__).resolve(), *objects]}
    variants = {
        'global-origin': (adapter, 'const auto elapsed=ns-origin;', 'const auto elapsed=ns;', 'nextWakeupDelayNs(origin+62)==1'),
        'rounded-clock': (adapter, '(elapsed/125)*2+((elapsed%125)*2)/125', 'elapsed/63', 'read(origin+125)==2'),
        'future-query': (adapter, 'auto timer=s.timer;', 'auto& timer=m_signals->timer;', 'nextWakeupDelayNs(origin+1000)==0'),
        'missing-ack': (runtime, 'm_irqAcceptance->acceptCheckedIrq(line,at);', '(void)line;', 'ram[16]==i'),
        'missing-epoch': (runtime, 'm_epochSource->startCheckedEpoch(origin);', '(void)m_epochSource;', 'ram[16]==i+1'),
    }
    project = out / 'project'
    project.mkdir()
    quote = lambda p: '"' + Path(p).resolve().as_posix() + '"'
    cmake = ['cmake_minimum_required(VERSION 3.20)', 'project(avr_timer_controls CXX)', 'set(CMAKE_CXX_STANDARD 20)']
    includes = [ROOT / p for p in ('core/src', 'core/src/mcu/lqemu', 'core/include', 'engine/cpu/include',
                'engine/core/include', 'engine/chips/include', 'engine/cpu/avr')]
    includes += [a.eigen, a.json / 'include']
    for label, (source, before, after, _) in variants.items():
        text = source.read_text(encoding='utf-8')
        assert text.count(before) == 1, label
        variant = out / (label + '.cpp')
        variant.write_text(text.replace(before, after), encoding='utf-8', newline='\n')
        bindings[str(variant)] = sha(variant)
        cmake += ['add_executable(' + label + ' ' + ' '.join(quote(p) for p in [variant, test, *objects]) + ')',
                  'target_include_directories(' + label + ' PRIVATE ' + ' '.join(map(quote, includes)) + ')',
                  'target_link_libraries(' + label + ' PRIVATE ' + quote(archive) + ')']
    (project / 'CMakeLists.txt').write_text('\n'.join(cmake) + '\n', encoding='utf-8', newline='\n')
    bindings[str(project / 'CMakeLists.txt')] = sha(project / 'CMakeLists.txt')
    env = vc_environment()
    env['PATH'] = 'C:/Program Files/CMake/bin;' + env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'
    cc = shutil.which('cl', path=env['PATH'])
    commands, artifacts = [], {}

    def run(name, cmd, expected=0):
        cmd = list(map(str, cmd))
        cmd[0] = shutil.which(cmd[0], path=env['PATH']) or cmd[0]
        with (out / (name + '.log')).open('wb') as log:
            result = subprocess.run(cmd, cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=300)
        commands.append(dict(name=name, command=cmd, returncode=result.returncode, expected=expected))
        save(out / 'commands.json', commands)
        assert result.returncode == expected, name

    dest = out / 'build'
    run('configure', ['cmake', '-S', project, '-B', dest, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_CXX_COMPILER=' + cc])
    run('build', ['cmake', '--build', dest, '--parallel', '2'])
    baseline_case = next(c['command'] for c in report['commands'] if c['name'] == 'atmega328p-timer-2-0-123456789')
    for label, (_, _, _, expected_text) in variants.items():
        exe = dest / (label + '.exe')
        run(label, [exe, *baseline_case[1:]], 1)
        assert expected_text in (out / (label + '.log')).read_text(encoding='utf-8'), label
        artifacts[str(exe)] = sha(exe)
    for p, digest in {**bindings, **artifacts}.items():
        assert sha(p) == digest, p
    save(out / 'report.json', dict(passed=True, baseline=str(base), inputs=bindings, artifacts=artifacts,
         commands=commands, controls=len(variants), originalCoreObjectsUnchanged=True))
    print('AVR Timer0 Core controls passed: ' + str(out))


if __name__ == '__main__':
    main()
