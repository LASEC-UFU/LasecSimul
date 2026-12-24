"""Verify ESP32 GPIO/IO_MUX CMake targets and register specifications.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import time
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--idf', type=Path, required=True)
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    files = subprocess.check_output(['git', 'ls-files', 'engine/cpu/include',
        'engine/cpu/src/engines.c', 'engine/cpu/test', 'engine/tests/cpu_api_test.c'],
        cwd=ROOT, text=True).splitlines()
    sources = [ROOT/name for name in files] + [ROOT/'engine/CMakeLists.txt',
        ROOT/'engine/ip/src/esp_irq.c', ROOT/'engine/ip/include/lqemu/esp_irq.h',
        ROOT/'engine/tests/esp_irq_test.c', ROOT/'engine/ip/src/esp_gpio.c', ROOT/'engine/ip/include/lqemu/esp_gpio.h', ROOT/'engine/tests/esp_gpio_test.c', Path(__file__).resolve()]
    inputs = {str(path): sha(path) for path in sources}
    commands, artifacts = [], {}
    specification={}
    for model in ('esp32','esp32s3'):
        for name in ('register/soc/gpio_reg.h','register/soc/io_mux_reg.h','register/soc/reg_base.h','include/soc/interrupts.h','include/soc/soc_caps.h','gpio_periph.c'):
            path=args.idf.resolve()/'components/soc'/model/name
            specification[str(path)]=sha(path)
    commit=subprocess.check_output(['git','-C',str(args.idf),'rev-parse','HEAD'],text=True).strip()
    for compiler in ('gcc', 'msvc'):
        env = dict(os.environ) if compiler == 'gcc' else vc_environment()
        env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;' + env['PATH']
        cc = shutil.which('gcc' if compiler == 'gcc' else 'cl', path=env['PATH'])
        cmake = shutil.which('cmake', path=env['PATH'])
        ctest = shutil.which('ctest', path=env['PATH'])
        for tool in (cc, cmake, ctest):
            inputs[tool] = sha(tool)
        build = out/compiler
        rows = [('configure', [cmake, '-S', ROOT/'engine', '-B', build, '-G', 'Ninja',
                  '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_C_COMPILER='+cc]),
                ('build', [cmake, '--build', build, '--target', 'esp_gpio_test', 'esp_irq_test', 'cpu_api_test', '--parallel', '2']),
                ('ctest', [ctest, '--test-dir', build, '-R', '^(esp_gpio_test|esp_irq_test|cpu_api_test)$', '--output-on-failure', '-V'])]
        for name, command in rows:
            command = [str(value) for value in command]
            started = time.monotonic()
            result = subprocess.run(command, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, timeout=90)
            log = out/(compiler+'-'+name+'.log')
            log.write_bytes(result.stdout)
            commands.append(dict(name=compiler+'-'+name, command=command,
                returncode=result.returncode, seconds=time.monotonic()-started,
                log=log.name, logSha256=sha(log)))
            save(out/'commands.json', commands)
            assert result.returncode == 0, (name, result.stdout.decode(errors='replace'))
            if name == 'ctest':
                assert b'ESP IRQ cases=10752' in result.stdout
                assert b'ESP GPIO pads=79 driveCases=20224 irqCases=7584' in result.stdout
                assert re.search(rb'100% tests passed(?:, 0 tests failed)? out of 3', result.stdout)
        for target in ('esp_gpio_test', 'esp_irq_test', 'cpu_api_test'):
            exe = build/(target+'.exe')
            artifacts[str(exe)] = sha(exe)
    for path, digest in {**inputs,**specification}.items():
        assert sha(path) == digest, path
    save(out/'report.json', dict(passed=True, scope='fresh GCC/MSVC CMake builds; GPIO/IO_MUX, IRQ model and default CPU registry',
        inputs=inputs, artifacts=artifacts, commands=commands, testsPerCompiler=3, casesPerCompiler=10752, gpioDriveCasesPerCompiler=20224,gpioIrqCasesPerCompiler=7584,specification=specification,idfCommit=commit))
    print(json.dumps(dict(passed=True, output=str(out))))


if __name__ == '__main__':
    main()
