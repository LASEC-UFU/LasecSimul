#!/usr/bin/env python3
"""Native own-clock restoration and exact clock translation regression campaign.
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
        for control in ('normal', 'drop-apply', 'drop-phase', 'foreign', 'output'):
            report = test(build, clock, acceptance, probe='clock-restore', inventory=inventory,
                          restore_control=control)
            path = output.with_name('2026-12-20-tcg-clock-restore-' + clock +
                                    ('' if control == 'normal' else '-' + control) + '.json')
            path.write_text(json.dumps(report, indent=2) + '\n')
            valid = (report['passed'] and report['checks'] >= 1900 if control == 'normal'
                     else not report['passed'] and not report['timedOut'] and report['returncode'] != 0
                     and report['clockRestoreExpectedFaultDetected'])
            reports.append(dict(file=path.name, sha256=sha(path), expectedPass=control == 'normal', valid=bool(valid)))
            if not valid:
                break
        if not reports[-1]['valid']:
            break
        report = test(build, clock, acceptance, probe='snapshot', inventory=inventory)
        path = output.with_name('2026-12-20-tcg-clock-restore-snapshot-' + clock + '.json')
        path.write_text(json.dumps(report, indent=2) + '\n')
        valid = report['passed'] and report['checks'] >= 146019
        reports.append(dict(file=path.name, sha256=sha(path), expectedPass=True, valid=valid))
        if not valid:
            break
    observations = [dict(file=p.name, sha256=sha(p)) for p in sorted(
        output.parent.glob('2026-12-20-tcg-clock-restore-*-development.json'))]
    result = dict(passed=len(reports) == 12 and all(r['valid'] for r in reports), reports=reports,
                  developmentObservations=observations, campaignSha256=sha(Path(__file__)),
                  driverSha256=sha(Path(__file__).with_name('test_tcg_prepared_run.py')),
                  oracleSha256=sha(Path(__file__).with_name('clock_restore_oracle.py')),
                  baseAcceptanceSha256=sha(acceptance), inventorySha256=sha(inventory),
                  scope='native owner CPU own-clock restoration preserving global/bias/raw count; exact rational '
                        'and correctly rounded binary64 translation with Fraction oracle, guards and snapshot regressions; '
                        'not aggregate CPU/device load or IRQ/temporal/pending-service validation, full API, lifecycle or production')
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
