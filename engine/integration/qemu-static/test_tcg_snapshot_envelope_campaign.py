#!/usr/bin/env python3
"""Nonmutating snapshot envelope preflight, producer controls and regressions.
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
    controls = ('normal', 'cycles', 'omit-nvic', 'partial-write',
                'envelope-magic', 'envelope-clock', 'envelope-output')
    for clock in ('legacy', 'rational'):
        for control in controls:
            report = test(build, clock, acceptance, probe='snapshot', snapshot_control=control, inventory=inventory)
            path = output.with_name('2026-12-20-tcg-envelope-' + clock +
                                    ('' if control == 'normal' else '-' + control) + '.json')
            path.write_text(json.dumps(report, indent=2) + '\n')
            valid = (report['passed'] and report['checks'] >= 80000 and report['snapshotEnvelopeCases'] >= 40000
                     if control == 'normal' else not report['passed'] and not report['timedOut']
                     and report['returncode'] != 0 and report['snapshotExpectedFaultDetected'])
            reports.append(dict(file=path.name, sha256=sha(path), expectedPass=control == 'normal', valid=valid))
            if not valid:
                break
        if not reports[-1]['valid']:
            break
        for probe, minimum in [('reset', 313), ('atomic', 93)]:
            report = test(build, clock, acceptance, probe=probe)
            path = output.with_name('2026-12-20-tcg-envelope-' + probe + '-' + clock + '.json')
            path.write_text(json.dumps(report, indent=2) + '\n')
            valid = report['passed'] and report['checks'] >= minimum
            reports.append(dict(file=path.name, sha256=sha(path), expectedPass=True, valid=valid))
            if not valid:
                break
        if not reports[-1]['valid']:
            break
    observations = [dict(file=path.name, sha256=sha(path)) for path in sorted(
        output.parent.glob('2026-12-20-tcg-envelope-*-development.json'))]
    result = dict(passed=len(reports) == 18 and all(row['valid'] for row in reports),
                  reports=reports, developmentObservations=observations,
                  campaignSha256=sha(Path(__file__)),
                  driverSha256=sha(Path(__file__).with_name('test_tcg_prepared_run.py')),
                  baseAcceptanceSha256=sha(acceptance),
                  scope='owner snapshot envelope compatibility/bounds/output preservation, '
                        'producer controls and real Thumb/WFI/lockup/reset/atomic regressions; '
                        'not native payload validation, public load, later-time restoration, production or complete CPU API')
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
