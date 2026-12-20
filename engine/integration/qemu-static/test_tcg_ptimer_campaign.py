#!/usr/bin/env python3
"""Bound ptimer phase campaign and CPU reset regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from test_tcg_ptimer_rebase import sha, test
from test_tcg_prepared_run import test as cpu_test


def campaign(build, acceptance, inventory, output):
    reports = []
    for clock in ('legacy', 'rational'):
        for control in ('normal', 'drop', 'shift-one'):
            report = test(build, clock, acceptance, inventory, control)
            path = output.with_name('2026-12-20-tcg-ptimer-' + clock +
                                    ('' if control == 'normal' else '-' + control) + '.json')
            path.write_text(json.dumps(report, indent=2) + '\n')
            valid = (report['passed'] and report['checks'] >= 667 if control == 'normal' else
                     not report['passed'] and not report['timedOut'] and report['returncode'] != 0
                     and report['expectedFaultDetected'])
            reports.append(dict(file=path.name, sha256=sha(path), expectedPass=control == 'normal', valid=valid))
            if not valid:
                break
        if not reports[-1]['valid']:
            break
        report = cpu_test(build, clock, acceptance, probe='reset')
        path = output.with_name('2026-12-20-tcg-ptimer-reset-' + clock + '.json')
        path.write_text(json.dumps(report, indent=2) + '\n')
        valid = report['passed'] and report['checks'] >= 313
        reports.append(dict(file=path.name, sha256=sha(path), expectedPass=True, valid=valid))
        if not valid:
            break
    observations = [dict(file=path.name, sha256=sha(path)) for path in sorted(
        output.parent.glob('2026-12-20-tcg-ptimer-*-development.json'))]
    result = dict(passed=len(reports) == 8 and all(row['valid'] for row in reports),
                  reports=reports, developmentObservations=observations,
                  campaignSha256=sha(Path(__file__)), timerDriverSha256=sha(Path(__file__).with_name('test_tcg_ptimer_rebase.py')),
                  cpuDriverSha256=sha(Path(__file__).with_name('test_tcg_prepared_run.py')),
                  baseAcceptanceSha256=sha(acceptance), inventorySha256=sha(inventory),
                  scope='component timer rebase with controlled virtual clock; real CPU reset regressions; '
                        'not full CPU save/load, scheduler integration or production acceptance')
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
