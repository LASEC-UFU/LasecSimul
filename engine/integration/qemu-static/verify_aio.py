#!/usr/bin/env python3
"""Check the Windows readiness source replacement only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import statistics
from verify_notify import verify
ROOT = Path(__file__).resolve().parents[3]
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('inventory', 'source', 'build', 'dll', 'differential', 'basic', 'multi', 'reference-basic', 'reference-multi', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--sockets', type=Path)
    parser.add_argument('--socket-before', type=Path)
    parser.add_argument('--idle-benchmark', type=Path)
    parser.add_argument('--header', action='store_true')
    args = parser.parse_args()
    try:
        entries = [('sources', 'util/aio-win32.c')]
        if args.header: entries.append(('includes', 'include/block/aio.h'))
        result = verify(args.inventory, args.source, args.dll, args.differential,
                        manifest_name='.lqemu-static-aio-win32.json', entries=entries,
                        scope=('Windows host readiness source and owned context header; async/BH infrastructure remains; not distribution approval'
                               if args.header else 'Windows host readiness source replacement only; block/aio.h and async/BH infrastructure remain; not distribution approval'))
        manifest = json.loads((args.source / '.lqemu-static-aio-win32.json').read_text())
        if 'include/block/aio.h' in manifest['outputs'] and not args.header:
            raise ValueError('owned context layout requires --header verification')
        inventory = json.loads(args.inventory.read_text())
        for name, digest in manifest['outputs'].items():
            section = 'includes' if name.startswith('include/') else 'sources'
            if inventory[section][name]['sha256'] != digest or sha(args.source / name) != digest:
                raise ValueError(f'compiled staging output differs: {name}')
        for name, digest in manifest['sources'].items():
            if sha(ROOT / name) != digest: raise ValueError(f'staging input changed: {name}')
        object_hash = sha(args.build / 'libqemuutil.a.p/util_aio-win32.c.obj')
        for path, count in ((args.basic, 27), (args.multi, 5)):
            report = json.loads(path.read_text())
            lines = re.findall(r'^ok (\d+) (.+)$', report['output'], re.M)
            if not report['passed'] or report['returncode'] != 0 or len(lines) != count or {int(row[0]) for row in lines} != set(range(1, count + 1)):
                raise ValueError('candidate AIO coverage incomplete')
            if report['aio_object_sha256'] != object_hash: raise ValueError('candidate AIO unit object differs')
            if args.header and report.get('context_header_sha256') != manifest['outputs']['include/block/aio.h']:
                raise ValueError('unit campaign did not record the installed context header')
        before = json.loads(args.reference_basic.read_text())
        concurrent_before = json.loads(args.reference_multi.read_text())
        if not concurrent_before['passed'] or len(concurrent_before['cases']) != 5:
            raise ValueError('reference concurrency coverage incomplete')
        if before['aio_object_sha256'] != concurrent_before['aio_object_sha256'] or before['aio_object_sha256'] == object_hash:
            raise ValueError('reference/candidate object provenance mismatch')
        if not before['passed'] and ('test_timer_schedule' not in before['output'] or len(before['cases']) != 11):
            raise ValueError('unaccounted reference baseline failure')
        result['unit_contracts'] = {'candidate_basic_passed': 27, 'candidate_concurrent_passed': 5,
                                   'reference_basic_passed': before['passed'],
                                   'reference_basic_observation': None if before['passed'] else 'aborted at timer schedule assertion after eleven passed cases; preserved, not counted as a passing baseline',
                                   'reference_concurrent_passed': 5, 'candidate_aio_object_sha256': object_hash}
        result['unit_reports'] = {str(p): sha(p) for p in (args.basic, args.multi, args.reference_basic, args.reference_multi)}
        if args.sockets:
            sockets = json.loads(args.sockets.read_text())
            if not sockets['passed'] or sockets['returncode'] != 0: raise ValueError('socket contracts failed')
            if args.header and sockets.get('context_header_sha256') != manifest['outputs']['include/block/aio.h']:
                raise ValueError('socket campaign used another context header')
            for name, digest in sockets['sources'].items():
                if sha(ROOT / name) != digest: raise ValueError(f'socket fixture source changed: {name}')
            samples = re.findall(r'^handles round=(\d+) value=(\d+)$', sockets['output'], re.M)
            total = re.search(r'100 socket lifetimes baseline=(\d+) after=(\d+)', sockets['output'])
            if not total or len(samples) != 100 or {int(row[0]) for row in samples} != set(range(100)):
                raise ValueError('socket handle campaign incomplete')
            if any(int(row[1]) > int(total[1]) for row in samples) or int(total[2]) > int(total[1]):
                raise ValueError('socket native handles grew')
            result['sockets'] = {'lifetimes': 100, 'handles_before': int(total[1]), 'handles_after': int(total[2]), 'report_sha256': sha(args.sockets)}
        if args.idle_benchmark:
            if not args.socket_before or not args.sockets: raise ValueError('microbenchmark needs both socket fixture reports')
            benchmark = json.loads(args.idle_benchmark.read_text())
            before = json.loads(args.socket_before.read_text())
            if not before['passed'] or not benchmark['passed'] or benchmark['rounds'] < 7: raise ValueError('idle campaign incomplete')
            for version, report in (('before', before), ('after', sockets)):
                if benchmark['binaries'][version]['sha256'] != report['executable_sha256']: raise ValueError('idle tested a different fixture')
            expected = {(version, i) for version in ('before', 'after') for i in range(benchmark['rounds'])}
            if len(benchmark['runs']) != len(expected) or {(row['version'], row['round']) for row in benchmark['runs']} != expected:
                raise ValueError('idle paired coverage incomplete')
            for row in benchmark['runs']:
                times = [float(value) for value in re.findall(r'ns_per_poll=([0-9.]+)', row['output'])]
                if not row['passed'] or len(times) != 7 or times != row['timings_ns'] or statistics.median(times) != row['median_ns']:
                    raise ValueError('idle raw measurements mismatch')
            medians = {version: statistics.median(row['median_ns'] for row in benchmark['runs'] if row['version'] == version) for version in ('before', 'after')}
            if medians != benchmark['medians_ns']: raise ValueError('idle campaign summary mismatch')
            result['idle_microbenchmark'] = {'medians_ns': medians, 'rounds_each': benchmark['rounds'], 'report_sha256': sha(args.idle_benchmark),
                                            'scope': 'idle host-poll fixture only; not whole-system speed'}
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f'AIO evidence rejected: {error}\n')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('Windows AIO source verified experimentally; reference timer failure and remaining dependencies recorded')
