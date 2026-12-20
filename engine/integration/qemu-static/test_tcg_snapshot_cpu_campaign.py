#!/usr/bin/env python3
"""Cortex-M4 CPU snapshot grammar, owned copies and regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from test_tcg_prepared_run import test


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def campaign(build, acceptance, output, inventory):
    reports = []
    for clock in ('legacy', 'rational'):
        for control in ('normal', 'cpu-pc', 'cpu-rnr', 'cpu-unknown', 'cpu-copy'):
            report = test(build, clock, acceptance, probe='snapshot', snapshot_control=control, inventory=inventory)
            path = output.with_name('2026-12-20-tcg-cpu-state-' + clock +
                                    ('' if control == 'normal' else '-' + control) + '.json')
            path.write_text(json.dumps(report, indent=2) + '\n')
            valid = (report['passed'] and report['checks'] >= 144000 and report['snapshotCpuCases'] >= 7000
                     if control == 'normal' else not report['passed'] and not report['timedOut']
                     and report['returncode'] != 0 and report['snapshotExpectedFaultDetected'])
            reports.append(dict(file=path.name, sha256=sha(path), expectedPass=control == 'normal', valid=valid))
            if not valid:
                break
        if not reports[-1]['valid']:
            break
        for probe, minimum in [('reset', 313), ('atomic', 93)]:
            report = test(build, clock, acceptance, probe=probe)
            path = output.with_name('2026-12-20-tcg-cpu-state-' + probe + '-' + clock + '.json')
            path.write_text(json.dumps(report, indent=2) + '\n')
            valid = report['passed'] and report['checks'] >= minimum
            reports.append(dict(file=path.name, sha256=sha(path), expectedPass=True, valid=valid))
            if not valid:
                break
        if not reports[-1]['valid']:
            break
    result = dict(passed=len(reports) == 14 and all(row['valid'] for row in reports), reports=reports,
                  campaignSha256=sha(Path(__file__)),
                  driverSha256=sha(Path(__file__).with_name('test_tcg_prepared_run.py')),
                  oracleSha256=sha(Path(__file__).with_name('snapshot_cpu_oracle.py')),
                  controllerOracleSha256=sha(Path(__file__).with_name('snapshot_controller_oracle.py')),
                  baseAcceptanceSha256=sha(acceptance),
                  scope='Cortex-M4 CPU/common and ARM-v22 grammar and selected register invariants, '
                        'owned native section copies and independent binary oracle; '
                        'not aggregate temporal/IRQ or pending-service execution policy, state application, '
                        'complete load, other CPU models or production integration')
    output.write_text(json.dumps(result, indent=2) + '\n')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--inventory', type=Path, required=True)
    parser.add_argument('--acceptance', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    result = campaign(args.build.resolve(), args.acceptance, args.output, args.inventory)
    raise SystemExit(0 if result['passed'] else 1)
