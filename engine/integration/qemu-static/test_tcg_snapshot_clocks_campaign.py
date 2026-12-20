#!/usr/bin/env python3
"""Snapshot-v2 exact clocks, malformed records and native-state regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from test_tcg_prepared_run import test


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def campaign(build, acceptance, inventory, output):
    reports = []
    for clock in ('legacy', 'rational'):
        for probe, controls in (
            ('snapshot', ('normal', 'clock-own', 'clock-mode', 'controller-overflow', 'cpu-copy', 'envelope-output')),
            ('clock-capture', ('normal', 'wire-own', 'wire-fraction', 'wire-output')),
        ):
            for control in controls:
                kwargs = {'snapshot_control' if probe == 'snapshot' else 'clock_control': control}
                report = test(build, clock, acceptance, probe=probe, inventory=inventory, **kwargs)
                path = output.with_name('2026-12-20-tcg-snapshot-v2-' + probe + '-' + clock +
                                        ('' if control == 'normal' else '-' + control) + '.json')
                path.write_text(json.dumps(report, indent=2) + '\n')
                if control == 'normal':
                    valid = report['passed'] and report['checks'] >= (146000 if probe == 'snapshot' else 1300)
                else:
                    evidence = report['snapshotExpectedFaultDetected'] if probe == 'snapshot' else report['clockExpectedFaultDetected']
                    valid = not report['passed'] and not report['timedOut'] and report['returncode'] != 0 and evidence
                reports.append(dict(file=path.name, sha256=sha(path), expectedPass=control == 'normal', valid=bool(valid)))
                if not valid:
                    break
            if not reports[-1]['valid']:
                break
        if not reports[-1]['valid']:
            break
    result = dict(passed=len(reports) == 20 and all(r['valid'] for r in reports), reports=reports,
                  campaignSha256=sha(Path(__file__)), driverSha256=sha(Path(__file__).with_name('test_tcg_prepared_run.py')),
                  clockOracleSha256=sha(Path(__file__).with_name('snapshot_clock_oracle.py')),
                  baseAcceptanceSha256=sha(acceptance), inventorySha256=sha(inventory),
                  scope='snapshot-v2 CPU/global clock serialization and nonmutating validation; native WFI/lockup gaps, '
                        'fractional rate codec roundtrips and malformed records; CPU/controller/envelope regressions; '
                        'not clock restoration, aggregate IRQ/temporal/pending-service policy, complete load, full API or production')
    output.write_text(json.dumps(result, indent=2) + '\n')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--acceptance', type=Path, required=True)
    parser.add_argument('--inventory', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    result = campaign(args.build.resolve(), args.acceptance, args.inventory, args.output)
    raise SystemExit(0 if result['passed'] else 1)
