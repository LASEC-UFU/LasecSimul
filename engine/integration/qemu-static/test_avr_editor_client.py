"""Build and verify the checked AVR editor loader; permit verified compiled-JS reuse.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import time
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--reuse-compiled', type=Path, help='Accepted client manifest; all sources and compiled JS must match')
    args = parser.parse_args()
    ext = ROOT / 'extension'
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    paths = set((ext / 'src').rglob('*.ts')) | set((ext / 'test').rglob('*.ts')) | set(ext.glob('tsconfig*.json'))
    paths.update(ext / name for name in ('scripts/compile.js', 'package.json', 'package-lock.json'))
    paths.add(ROOT / 'project/schema/lsproj.schema.json')
    own = str(Path(__file__).resolve())
    inputs = {str(p): sha(p) for p in paths}
    reused = None
    if args.reuse_compiled:
        accepted = json.loads(args.reuse_compiled.read_text(encoding='utf-8-sig'))
        assert accepted['passed'] and accepted['artifacts']
        provenance = {own}
        if accepted.get('reusedCompilation'):
            provenance.add(accepted['reusedCompilation']['manifest'])
        assert inputs == {p: h for p, h in accepted['inputs'].items() if p not in provenance}
        for field in ('inputs', 'artifacts', 'tools'):
            for name, digest in accepted[field].items():
                assert sha(name) == digest, name
        reused = dict(manifest=str(args.reuse_compiled.resolve()), sha256=sha(args.reuse_compiled))
        inputs[str(args.reuse_compiled.resolve())] = reused['sha256']
    inputs[own] = sha(own)
    save(out / 'inputs.json', inputs)
    node = shutil.which('node')
    assert node
    tools = {node: sha(node)}
    commands = []
    cases = [] if reused else [('compile', ['scripts/compile.js']),
                              ('compile-tests', ['node_modules/typescript/bin/tsc', '-p', 'tsconfig.test.json'])]
    cases += [('insertion', ['out-test/src/mcu/checkedMcuInsertion.test.js']),
              ('firmware', ['out-test/src/mcu/checkedMcuFirmware.test.js']),
              ('serializer', ['out-test/test/project/ProjectSerializer.test.js']),
              ('editor', ['out-test/src/project/checkedMcuProject.test.js']),
              ('client', ['out-test/src/ipc/CoreClient.test.js']),
              ('schematic', ['out-test/src/core/schematicModel.test.js']),
              ('speed', ['out-test/src/core/coreLifecycle.test.js'])]
    for name, arguments in cases:
        command = [node, *arguments]
        start = time.monotonic()
        with (out / (name + '.log')).open('wb') as log:
            result = subprocess.run(command, cwd=ext, stdout=log, stderr=subprocess.STDOUT, timeout=300)
        commands.append(dict(name=name, command=command, returncode=result.returncode, seconds=time.monotonic() - start))
        save(out / 'commands.json', commands)
        assert result.returncode == 0, name
    artifacts = {str(p): sha(p) for folder in ('out-test', 'out-webview') for p in (ext / folder).rglob('*.js')}
    if reused:
        assert artifacts == accepted['artifacts']
    for name, digest in {**inputs, **tools}.items():
        assert sha(name) == digest, name
    save(out / 'report.json', dict(passed=True, inputs=inputs, tools=tools, artifacts=artifacts,
                                   commands=commands, compilationReused=bool(reused), reusedCompilation=reused))
    print(json.dumps(dict(passed=True, output=str(out), compilationReused=bool(reused))))


if __name__ == '__main__':
    main()
