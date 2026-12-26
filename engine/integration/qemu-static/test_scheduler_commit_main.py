"""Run existing accepted-state CTests against the current production build.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import shutil
import subprocess
from pathlib import Path
from test_service_api import ROOT, sha, save, vc_environment


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('core', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    report = json.loads(args.core.read_text(encoding='utf-8'))
    assert report['passed'] and report['productionMain']

    def verify():
        for group in ('inputs', 'protected', 'artifacts'):
            for file, digest in report[group].items():
                assert sha(file) == digest, file

    verify()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    # Main receipts inventory every cached object, including old test objects.
    # Rebuild tests in a copy so the already validated Main graph is immutable.
    build = out / 'core'
    shutil.copytree(Path(report['core']).parent, build)
    cache = build / 'CMakeCache.txt'
    cache.rename(build / 'CMakeCache.reference.txt')
    cache.write_bytes(b'')
    configure = next(row['command'].copy() for row in report['commands'] if row['name'] == 'configure')
    configure[configure.index('-B') + 1] = str(build)
    env = vc_environment()
    env['PATH'] = 'C:/Program Files/CMake/bin;C:/SourceCode/tools/msys64/ucrt64/bin;' + env['PATH']
    env['VSLANG'] = '1033'
    commands, artifacts = [], {}
    for name, command in (
        ('configure', configure),
        ('build', ['cmake', '--build', str(build), '--target', 'scheduler_access_interrupt_test',
                   'scheduler_accepted_commit_test', '--parallel', '1']),
        ('ctest', ['ctest', '--test-dir', str(build), '-R', '^scheduler_(access_interrupt|accepted_commit)$',
                   '--output-on-failure'])):
        log = out / (name + '.log')
        with log.open('wb') as stream:
            result = subprocess.run(command, cwd=ROOT, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=240)
        commands.append(dict(name=name, command=command, returncode=result.returncode, log=str(log)))
        artifacts[str(log)] = sha(log)
        save(out / 'commands.json', commands)
        assert not result.returncode, log
    assert '100% tests passed out of 2' in (out / 'ctest.log').read_text(encoding='utf-8')
    for file in (build / 'scheduler_access_interrupt_test.exe', build / 'scheduler_accepted_commit_test.exe',
                 build / 'CTestTestfile.cmake'):
        artifacts[str(file)] = sha(file)
    verify()
    save(out / 'report.json', dict(passed=True,
        inputs={str(file.resolve()): sha(file) for file in (args.core, Path(__file__))},
        artifacts=artifacts, commands=commands, tests=2, productionConfiguration=True, mainArtifactsUnchanged=True))
    print(json.dumps(dict(passed=True, tests=2)))


if __name__ == '__main__':
    main()
