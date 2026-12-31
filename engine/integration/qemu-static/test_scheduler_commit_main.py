"""Run existing accepted-state CTests against the current production build.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import shutil
import subprocess
import uuid
from pathlib import Path
from test_service_api import ROOT, sha, save, vc_environment


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('core', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--borrowed-access', action='store_true')
    parser.add_argument('--command-input', action='store_true')
    parser.add_argument('--peripheral-input',action='store_true')
    parser.add_argument('--before-event',action='store_true')
    parser.add_argument('--cache-root',type=Path,help='Reuse an immutable prior test build after reconfiguration')
    args = parser.parse_args()
    assert not args.command_input or args.borrowed_access
    assert not args.peripheral_input or args.command_input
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
    cache=args.cache_root.resolve() if args.cache_root else Path(report['core']).parent
    cacheHashes={str(file.resolve()):sha(file) for file in cache.rglob('*') if file.is_file()}
    shutil.copytree(cache, build)
    cache = build / 'CMakeCache.txt'
    cache.rename(build / ('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'))
    cache.write_bytes(b'')
    configure = next(row['command'].copy() for row in report['commands'] if row['name'] == 'configure')
    configure[configure.index('-B') + 1] = str(build)
    env = vc_environment()
    env['PATH'] = 'C:/Program Files/CMake/bin;C:/SourceCode/tools/msys64/ucrt64/bin;' + env['PATH']
    env['VSLANG'] = '1033'
    commands, artifacts = [], {}
    targets = ['scheduler_access_interrupt_test', 'scheduler_accepted_commit_test']
    pattern = '^scheduler_(access_interrupt|accepted_commit)$'
    tests = 2
    if args.borrowed_access:
        targets += ['scheduler_input_domain_test', 'scheduler_borrowed_access_test']
        pattern = '^scheduler_(access_interrupt|accepted_commit|input_domain|borrowed_access)$'
        tests = 4
    if args.command_input:
        targets += ['command_queue_input_test']
        pattern = '^((scheduler_(access_interrupt|accepted_commit|input_domain|borrowed_access))|command_queue_input)$'
        tests = 5
    if args.peripheral_input:
        targets += ['scheduler_prepared_inputs_test']
        pattern = '^((scheduler_(access_interrupt|accepted_commit|input_domain|borrowed_access|prepared_inputs))|command_queue_input)$'
        tests = 6
    if args.before_event:
        assert args.peripheral_input
        targets+=['scheduler_before_event_test']
        pattern='^((scheduler_(access_interrupt|accepted_commit|input_domain|borrowed_access|prepared_inputs|before_event))|command_queue_input)$'
        tests=7
    for name, command in (
        ('configure', configure),
        ('build', ['cmake', '--build', str(build), '--target', *targets, '--parallel', '1']),
        ('ctest', ['ctest', '--test-dir', str(build), '-R', pattern,
                   '--output-on-failure'])):
        log = out / (name + '.log')
        with log.open('wb') as stream:
            result = subprocess.run(command, cwd=ROOT, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=240)
        commands.append(dict(name=name, command=command, returncode=result.returncode, log=str(log)))
        artifacts[str(log)] = sha(log)
        save(out / 'commands.json', commands)
        assert not result.returncode, log
    assert f'100% tests passed out of {tests}' in (out / 'ctest.log').read_text(encoding='utf-8')
    for file in (*(build / (target + '.exe') for target in targets), build / 'CTestTestfile.cmake'):
        artifacts[str(file)] = sha(file)
    verify()
    for file,digest in cacheHashes.items():assert sha(file)==digest,file
    save(out / 'report.json', dict(passed=True,
        inputs={str(file.resolve()): sha(file) for file in (args.core, Path(__file__))},
        protected=cacheHashes,testCacheReused=args.cache_root is not None,
        artifacts=artifacts, commands=commands, tests=tests, productionConfiguration=True, mainArtifactsUnchanged=True))
    print(json.dumps(dict(passed=True, tests=tests)))


if __name__ == '__main__':
    main()
