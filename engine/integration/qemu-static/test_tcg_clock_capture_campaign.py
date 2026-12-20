#!/usr/bin/env python3
"""Exact CPU/global clock sampling, controls and snapshot regressions.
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
        for control in ('normal', 'global-as-own', 'drop-fraction', 'error-output'):
            report = test(build, clock, acceptance, probe='clock-capture', inventory=inventory, clock_control=control)
            path = output.with_name('2026-12-20-tcg-clock-capture-' + clock +
                                    ('' if control == 'normal' else '-' + control) + '.json')
            path.write_text(json.dumps(report, indent=2) + '\n')
            valid = (report['passed'] if control == 'normal' else not report['passed']
                     and not report['timedOut'] and report['returncode'] != 0
                     and report['clockExpectedFaultDetected'])
            reports.append(dict(file=path.name, sha256=sha(path), expectedPass=control == 'normal', valid=valid))
            if not valid:
                break
        if not reports[-1]['valid']:
            break
        report = test(build, clock, acceptance, probe='snapshot', inventory=inventory)
        path = output.with_name('2026-12-20-tcg-clock-capture-snapshot-' + clock + '.json')
        path.write_text(json.dumps(report, indent=2) + '\n')
        valid = report['passed'] and report['checks'] >= 144645
        reports.append(dict(file=path.name, sha256=sha(path), expectedPass=True, valid=valid))
        if not valid:
            break
    observations = [dict(file=path.name, sha256=sha(path)) for path in sorted(
        output.parent.glob('2026-12-20-tcg-clock-capture-*-development.json'))]
    result = dict(passed=len(reports) == 10 and all(row['valid'] for row in reports), reports=reports,
                  developmentObservations=observations, campaignSha256=sha(Path(__file__)),
                  driverSha256=sha(Path(__file__).with_name('test_tcg_prepared_run.py')),
                  baseAcceptanceSha256=sha(acceptance), inventorySha256=sha(inventory),
                  scope='read-only native owner CPU/global clock sample, mode-specific phase and rate; '
                        'composed icount component plus snapshot-v2 regressions using the composed clock capture; '
                        'not clock restoration, complete load, production or full CPU API')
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
