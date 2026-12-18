#!/usr/bin/env python3
"""Verify source/header replacement and actual pool/MCU contracts.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import re
from pathlib import Path
from verify_notify import verify
ROOT = Path(__file__).resolve().parents[3]
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('inventory', 'source', 'build', 'dll', 'differential', 'reference-contracts', 'candidate-contracts', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--lifecycle', type=Path)
    args = parser.parse_args()
    try:
        result = verify(args.inventory, args.source, args.dll, args.differential,
                        manifest_name='.lqemu-static-thread-pool.json',
                        entries=(('sources', 'util/thread-pool.c'), ('includes', 'include/block/thread-pool.h')),
                        scope='host thread-pool source/header replacement only; AIO infrastructure remains; not distribution approval')
        manifest = json.loads((args.source / '.lqemu-static-thread-pool.json').read_text())
        for name, digest in manifest['sources'].items():
            if sha(ROOT / name) != digest: raise ValueError(f'staging input changed: {name}')
        contracts = []
        for path in (args.reference_contracts, args.candidate_contracts):
            report = json.loads(path.read_text())
            if not report['passed'] or report['returncode'] != 0: raise ValueError('pool contract campaign failed')
            for case in ('submit', 'submit-aio', 'submit-co', 'submit-many', 'cancel', 'cancel-async'):
                if not re.search(r'^ok \d+ /thread-pool/' + re.escape(case) + r'$', report['output'], re.M):
                    raise ValueError(f'pool contract missing: {case}')
            contracts.append(report)
        object_hash = sha(args.build / 'libqemuutil.a.p/util_thread-pool.c.obj')
        if contracts[1]['pool_object_sha256'] != object_hash or contracts[0]['pool_object_sha256'] == object_hash:
            raise ValueError('contract object provenance mismatch')
        result['contracts'] = {'reference_passed': True, 'candidate_passed': True, 'cases_each': 6,
                               'candidate_pool_object_sha256': object_hash}
        result['contract_reports'] = {str(p): sha(p) for p in (args.reference_contracts, args.candidate_contracts)}
        if args.lifecycle:
            lifecycle = json.loads(args.lifecycle.read_text())
            if not lifecycle['passed'] or lifecycle['returncode'] != 0: raise ValueError('owned pool lifecycle failed')
            for name, digest in lifecycle['sources'].items():
                if sha(ROOT / name) != digest: raise ValueError(f'lifecycle source changed: {name}')
            if lifecycle['sources']['engine/integration/qemu-static/thread-pool.c'] != manifest['sources']['engine/integration/qemu-static/thread-pool.c']:
                raise ValueError('lifecycle exercised another pool implementation')
            for label in ('limits', 'retirement', 'callbacks', 'teardown'):
                if f'ok {label}:' not in lifecycle['output']: raise ValueError(f'lifecycle case missing: {label}')
            samples = re.findall(r'^pool teardown round=(\d+) handles=(\d+)$', lifecycle['output'], re.M)
            summary = re.search(r'process handles before=(\d+) warmed=(\d+) after=(\d+)', lifecycle['output'])
            if not summary or len(samples) != 20 or {int(x[0]) for x in samples} != set(range(20)):
                raise ValueError('Windows resource-count campaign incomplete')
            if any(int(sample[1]) > int(summary[2]) for sample in samples) or int(summary[3]) > int(summary[2]):
                raise ValueError('Windows handles grew after warmup')
            result['lifecycle'] = {'cases': 4, 'pool_lifetimes': 21, 'handles_before': int(summary[1]),
                                   'handles_warmed': int(summary[2]), 'handles_after': int(summary[3]),
                                   'report_sha256': sha(args.lifecycle)}
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, f'pool evidence rejected: {error}\n')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('thread-pool replacement verified; AIO and other incompatible dependencies remain')
