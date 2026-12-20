#!/usr/bin/env python3
"""Native controller snapshot decoding and timestamp projection campaign.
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
    controls = ('normal', 'controller-nvic', 'controller-clock',
                'controller-overflow', 'controller-unshifted')
    for clock in ('legacy', 'rational'):
        for control in controls:
            report = test(build, clock, acceptance, probe='snapshot', snapshot_control=control, inventory=inventory)
            path = output.with_name('2026-12-20-tcg-controllers-' + clock +
                                    ('' if control == 'normal' else '-' + control) + '.json')
            path.write_text(json.dumps(report, indent=2) + '\n')
            valid = (report['passed'] and report['checks'] >= 130000 and report['snapshotControllerCases'] >= 23000
                     if control == 'normal' else not report['passed'] and not report['timedOut']
                     and report['returncode'] != 0 and report['snapshotExpectedFaultDetected'])
            reports.append(dict(file=path.name, sha256=sha(path), expectedPass=control == 'normal', valid=valid))
            if not valid:
                break
        if not reports[-1]['valid']:
            break
        for probe, minimum in [('reset', 313), ('atomic', 93)]:
            report = test(build, clock, acceptance, probe=probe)
            path = output.with_name('2026-12-20-tcg-controllers-' + probe + '-' + clock + '.json')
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
                  oracleSha256=sha(Path(__file__).with_name('snapshot_controller_oracle.py')),
                  baseAcceptanceSha256=sha(acceptance),
                  scope='nonmutating native NVIC/SysTick/DWT payload decoder and timestamp projection; '
                        'real snapshot states, independent binary oracle and reset/atomic regressions; '
                        'not CPU payload validation, state application, complete load or production integration')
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
