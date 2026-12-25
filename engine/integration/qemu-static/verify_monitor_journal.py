# SPDX-License-Identifier: GPL-3.0-or-later
"""Observe a flushed resource journal before its final report exists."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import time


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--assembly', type=Path, required=True)
    p.add_argument('--output', type=Path, required=True)
    args = p.parse_args(); args.output.mkdir(parents=True, exist_ok=False)
    repo = Path(__file__).resolve().parents[3]
    sha = lambda file: hashlib.sha256(Path(file).read_bytes()).hexdigest()
    files = [Path(__file__).resolve(), repo / 'extension/test/e2e/benchmark-fpga-cadence.cjs',
             repo / 'engine/integration/qemu-static/monitor_simulation_processes.py', args.assembly.resolve()]
    inputs = {str(file): sha(file) for file in files}
    env = dict(os.environ); env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;' + env['PATH']
    probe = args.output / 'probe'
    command = [shutil.which('node'), str(files[1]), str(args.assembly), str(probe), '--production-poll', '--soak', '--soak-seconds=10', '--free-only']
    with (args.output / 'probe.log').open('wb') as stream:
        process = subprocess.Popen(command, env=env, cwd=repo, stdout=stream, stderr=subprocess.STDOUT)
        try:
            journal = probe / 'audio-0/resources/samples.jsonl'; final = journal.with_name('report.json')
            deadline = time.monotonic() + 12
            while True:
                if process.poll() is not None: raise RuntimeError('Probe ended before journal observation')
                if time.monotonic() > deadline: raise TimeoutError('Journal did not become readable')
                prefix = journal.read_bytes() if journal.exists() else b''
                if prefix.endswith(b'\n') and len(prefix.splitlines()) >= 2: break
                time.sleep(.05)
            assert not final.exists(), 'Final report already exists'
            parsed = [json.loads(line) for line in prefix.splitlines()]
            receipt = dict(passed=True, beforeFinalReport=True, bytes=len(prefix), rows=len(parsed), prefixSha256=hashlib.sha256(prefix).hexdigest())
            (args.output / 'mid-run-journal.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
        finally:
            code = process.wait(timeout=50)
    assert code == 0
    assert journal.read_bytes().startswith(prefix)
    resources = json.loads(final.read_text(encoding='utf-8'))
    assert resources['passed'] and [json.loads(line) for line in journal.read_bytes().splitlines()] == resources['samples']
    for file, digest in inputs.items(): assert sha(file) == digest, file
    result = dict(passed=True, inputs=inputs, command=command, returncode=code, observation=receipt,
                  finalSamples=len(resources['samples']), finalJournalSha256=sha(journal), finalReportSha256=sha(final),
                  noRawResourcePublication=True, powerLossRecoveryTested=False)
    (args.output / 'report.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(dict(passed=True, earlyRows=len(parsed), finalSamples=len(resources['samples']))))


if __name__ == '__main__': main()
