"""Build and verify the AVR Timer0 counter slice; no chip/board certification.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    names = subprocess.check_output(['git', 'ls-files', 'engine'], cwd=ROOT, text=True).splitlines()
    names += ['engine/cpu/avr/timer0.c', 'engine/cpu/avr/timer0.h', 'engine/tests/avr_timer0_test.c',
              'engine/integration/qemu-static/test_avr_timer0.py']
    paths = {ROOT / n for n in names if Path(n).suffix in ('.c', '.cpp', '.h', '.hpp', '.py', '.xml')}
    paths.add(ROOT / 'engine/CMakeLists.txt')
    inputs = {str(p): sha(p) for p in sorted(paths)}
    save(out / 'inputs.json', inputs)
    commands, artifacts, tools = [], {}, {}

    def run(name, command, env, expected=0):
        command = list(map(str, command))
        command[0] = shutil.which(command[0], path=env['PATH']) or command[0]
        with (out / (name + '.log')).open('wb') as log:
            result = subprocess.run(command, cwd=ROOT, env=env, stdout=log,
                                    stderr=subprocess.STDOUT, timeout=300)
        commands.append(dict(name=name, command=command, returncode=result.returncode, expected=expected))
        save(out / 'commands.json', commands)
        assert result.returncode == expected, name

    source = ROOT / 'engine/cpu/avr/timer0.c'
    text = source.read_text(encoding='utf-8')
    mutations = [
        ('compare-late', 'old==t->active[0]', '((old+1)&255)==t->active[0]'),
        ('suppression', 't->block_compare=true;', 't->block_compare=false;'),
        ('select-resets-phase', 'case 0x45:t->control_b=value&15;break;', 'case 0x45:t->control_b=value&15;t->phase=0;break;'),
        ('buffer-immediate', 'if(!pwm(t))t->active[i]=value;', 't->active[i]=value;'),
        ('w1c', 't->flags&=(uint8_t)~(value&7);', 't->flags=value&7;'),
        ('ack-all', 't->flags&=(uint8_t)~(1u<<i);', 't->flags=0;'),
        ('deadline-early', '*cycle=t->cycle+distance;', '*cycle=t->cycle+distance-1;'),
        ('ctc-greater-equal', 'old==t->active[0]', 'old>=t->active[0]'),
        ('tsm-alone', 'if(!(t->gtccr&1)){', 'if(!(t->gtccr&0x80)){'),
        ('fast-period', 't->counter=(uint8_t)(clear?0:old+1);', 't->counter=(uint8_t)(clear?1:old+1);'),
    ]
    for compiler in ('gcc', 'msvc'):
        folder = out / compiler
        folder.mkdir()
        env = vc_environment() if compiler == 'msvc' else dict(os.environ)
        env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;' + env['PATH']
        cc = shutil.which('cl' if compiler == 'msvc' else 'gcc', path=env['PATH'])
        assert cc
        for tool in (cc, shutil.which('cmake', path=env['PATH']), shutil.which('ninja', path=env['PATH'])):
            assert tool
            tools[tool] = sha(tool)

        def compile_and_run(label, timer_source, expected=0):
            exe = folder / (label + '.exe')
            files = [str(timer_source), str(ROOT / 'engine/tests/avr_timer0_test.c')]
            inc = str(ROOT / 'engine/cpu/avr')
            command = ([cc, '/nologo', '/std:c11', '/W4', '/WX', '/O2', '/I' + inc, *files,
                        '/Fe' + str(exe), '/Fo' + str(folder) + '/'] if compiler == 'msvc' else
                       [cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-O2', '-I' + inc, *files, '-o', str(exe)])
            run(compiler + '-' + label + '-build', command, env)
            run(compiler + '-' + label, [exe], env, expected)
            artifacts[str(exe)] = sha(exe)

        compile_and_run('timer0', source)
        for label, anchor, replacement in mutations:
            assert text.count(anchor) == 1, label
            mutant = folder / ('bad-' + label + '.c')
            mutant.write_text(text.replace(anchor, replacement), encoding='utf-8', newline='\n')
            compile_and_run('bad-' + label, mutant, 1)
        build = out / ('build-' + compiler)
        run(compiler + '-configure', ['cmake', '-S', ROOT / 'engine', '-B', build, '-G', 'Ninja',
            '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_C_COMPILER=' + cc,
            '-DLQEMU_WITH_AVR_CHECKED_EXPERIMENT=ON'], env)
        run(compiler + '-build', ['cmake', '--build', build, '-j', '8'], env)
        run(compiler + '-ctest', ['ctest', '--test-dir', build, '--output-on-failure'], env)
    for path, digest in {**inputs, **tools, **artifacts}.items():
        assert sha(path) == digest, path
    save(out / 'report.json', dict(passed=True, inputs=inputs, tools=tools, artifacts=artifacts,
         commands=commands, negativeControls=2 * len(mutations), integratedIntoCore=False,
         supportedModes=[0, 2, 3, 7], physicalCertification=False))
    print('AVR Timer0 counter campaign passed: ' + str(out))


if __name__ == '__main__':
    main()
