"""A failed FP comparison must preserve the diverging producer's output.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'integration/qemu-static'))
import test_cpu_profile as runner


class DiagnosticsTest(unittest.TestCase):
    def test_failed_fp_run_is_preserved(self):
        cpu = '[V] errors=0 faults=3 fault_errors=0 fpu=3 dsp=2 status=00010000,00010000,00080000'
        correct = ['[V] 2597 1421']*3
        wrong = ['[V] 2597 1421', '[V] 2598 1421', '[V] 2597 1421']
        def probe(exe, model):
            if exe.name == 'reference':
                return 0, [{'id': 1, 'return': [{}]}], '', ''
            return 1, [], '', 'Only Cortex-M CPUs without NEON are available'
        def execution(lines):
            result = {'lines': lines, 'fiberConfirmed': True, 'startupNs': 0,
                      'uartMonitor': {'dropped': 0}}
            return SimpleNamespace(returncode=0, stdout='EXATO '+json.dumps(result)+'\n', stderr='')
        with tempfile.TemporaryDirectory() as directory:
            report = Path(directory)/'report.json'
            def save(value):
                report.write_text(json.dumps(value))
            with patch.object(runner, 'probe', side_effect=probe), \
                 patch.object(runner, 'sha', return_value='fixture-hash'), \
                 patch.object(runner.subprocess, 'run', side_effect=[execution([cpu]*3),
                     execution([cpu]*3), execution(correct), execution(wrong)]):
                with self.assertRaisesRegex(ValueError, 'candidate/fp/0: actual='):
                    runner.test(Path('reference'), Path('candidate'), save)
            partial = json.loads(report.read_text())
            self.assertFalse(partial['passed'])
            self.assertFalse(partial['completed'])
            self.assertEqual(len(partial['firmwareRuns']), 4)
            last = partial['firmwareRuns'][-1]
            self.assertEqual(last['producer'], 'candidate')
            self.assertEqual(last['result']['lines'], wrong)
            self.assertIn('2598', last['stdout'])
            self.assertEqual(partial['referenceLines']['fp'], correct)


if __name__ == '__main__':
    unittest.main()
