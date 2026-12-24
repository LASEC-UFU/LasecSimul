"""Build/run original SAM UART/PMC vectors, sequential GCC and MSVC.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__: raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', type=Path, required=True)
    a = p.parse_args(); out = a.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    sources = [ROOT / name for name in (
        'engine/ip/src/sam_uart.c', 'engine/ip/include/lqemu/sam_uart.h',
        'engine/ip/src/sam_pmc.c', 'engine/ip/include/lqemu/sam_pmc.h',
        'engine/periph/src/tick_clock.c', 'engine/periph/include/lqemu/tick_clock.h',
        'engine/tests/sam_uart_test.c', 'engine/tests/sam_pmc_test.c', 'engine/tests/sam_usb_clock_test.c')]
    sources += [Path(__file__).resolve(), ROOT / 'engine/integration/qemu-static/test_service_api.py']
    inputs = {str(s): sha(s) for s in sources}; commands = []; artifacts = {}; runs = []
    for s in sources:
        target = out / 'source' / s.relative_to(ROOT); target.parent.mkdir(parents=True, exist_ok=True); target.write_bytes(s.read_bytes())

    def run(name, command, env):
        command = list(map(str, command)); start = time.monotonic()
        r = subprocess.run(command, cwd=out, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
        path = out / (name + '.log'); path.write_bytes(r.stdout)
        commands.append(dict(name=name, command=command, returncode=r.returncode, seconds=time.monotonic()-start,
                             log=path.name, logSha256=sha(path)))
        save(out / 'commands.json', commands)
        assert not r.returncode, (name, r.stdout.decode(errors='replace'))
        return r.stdout.decode(errors='replace')

    includes = [ROOT / 'engine/ip/include', ROOT / 'engine/periph/include']
    msvc = vc_environment()
    for compiler in ('gcc', 'msvc'):
        env = dict(os.environ) if compiler == 'gcc' else msvc
        if compiler == 'gcc': env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;' + env['PATH']
        cc = Path('C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe') if compiler == 'gcc' else Path(shutil.which('cl', path=env['PATH']))
        inputs[str(cc)] = sha(cc)
        for case in ('sam_uart', 'sam_pmc', 'sam_usb_clock'):
            directory = out / (compiler + '-' + case); directory.mkdir(); exe = directory / 'test.exe'
            units = [ROOT / ('engine/tests/' + case + '_test.c'), ROOT / 'engine/ip/src/sam_pmc.c']
            if case == 'sam_uart': units += [ROOT / 'engine/ip/src/sam_uart.c', ROOT / 'engine/periph/src/tick_clock.c']
            if compiler == 'gcc':
                command = [cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-O2', '-static', *['-I' + str(s) for s in includes], *units, '-o', exe]
            else:
                command = [cc, '/nologo', '/std:c11', '/W4', '/WX', '/O2', *['/I' + str(s) for s in includes], *units,
                           '/Fo' + str(directory) + '/', '/Fe' + str(exe)]
            run(compiler + '-' + case + '-build', command, env); artifacts[str(exe)] = sha(exe)
            text = run(compiler + '-' + case + '-run', [exe], env)
            if case == 'sam_uart': assert 'tx=5120 rx=2560 parity=5' in text
            runs.append(dict(compiler=compiler, case=case, output=text.strip(), passed=True))
    assert all(sha(s) == digest for s, digest in inputs.items())
    save(out / 'report.json', dict(passed=True, inputs=inputs, artifacts=artifacts, commands=commands, runs=runs,
                                  compilerJobs=1, testsSequential=True, physicalOracle=False))
    print(json.dumps(dict(passed=True, output=str(out), processes=len(runs))))


if __name__ == '__main__': main()
