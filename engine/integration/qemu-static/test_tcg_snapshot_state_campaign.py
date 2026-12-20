#!/usr/bin/env python3
"""Joined snapshot decoding, native IRQ consistency and clock regressions.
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
        for control in ('normal', 'irq-line', 'slot', 'service', 'output'):
            report = test(build, clock, acceptance, probe='snapshot', inventory=inventory, state_control=control)
            path = output.with_name('2026-12-20-tcg-snapshot-state-' + clock +
                                    ('' if control == 'normal' else '-' + control) + '.json')
            path.write_text(json.dumps(report, indent=2)+'\n')
            valid = (report['passed'] and report['checks'] >= 149000 if control == 'normal' else
                     not report['passed'] and not report['timedOut'] and report['returncode'] != 0
                     and report['snapshotStateExpectedFaultDetected'])
            reports.append(dict(file=path.name, sha256=sha(path), expectedPass=control == 'normal', valid=bool(valid)))
            if not valid:
                break
        if not reports[-1]['valid']:
            break
        report = test(build, clock, acceptance, probe='clock-restore', inventory=inventory)
        path = output.with_name('2026-12-20-tcg-snapshot-state-clock-restore-' + clock + '.json')
        path.write_text(json.dumps(report, indent=2)+'\n')
        valid = report['passed'] and report['checks'] >= 1962
        reports.append(dict(file=path.name, sha256=sha(path), expectedPass=True, valid=valid))
        if not valid:
            break
    result = dict(passed=len(reports) == 12 and all(r['valid'] for r in reports), reports=reports,
                  campaignSha256=sha(Path(__file__)), driverSha256=sha(Path(__file__).with_name('test_tcg_prepared_run.py')),
                  oracleSha256=sha(Path(__file__).with_name('snapshot_state_oracle.py')),
                  baseAcceptanceSha256=sha(acceptance), inventorySha256=sha(inventory),
                  scope='joined owned CPU/controller/clock decoding with selected native NVIC priority and HARD consistency, '
                        'nested native exception entry, guest SHCSR active-bit states, all priority groups and nonexecuting '
                        'service classification; not complete temporal/resume-service policy, aggregate load, production, full API or lifecycle')
    output.write_text(json.dumps(result, indent=2)+'\n')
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
