"""Run the actual extension checked firmware loader against the complete Core graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('native', 'client', 'output'):
        parser.add_argument('--' + option, type=Path, required=True)
    parser.add_argument('--production-manifest', type=Path, help='Accepted official lasecsimul-core build with the same sources')
    args = parser.parse_args()
    native_dir = args.native.resolve()
    native_manifest = native_dir / 'report.json'
    client_manifest = args.client.resolve()
    native = json.loads(native_manifest.read_text(encoding='utf-8-sig'))
    client = json.loads(client_manifest.read_text(encoding='utf-8-sig'))
    assert native['passed'] and native['compiler'] == 'msvc' and native['ipcEpochs'] == 32
    assert client['passed'] and client['artifacts']
    inputs = {str(p): sha(p) for p in (native_manifest, client_manifest, Path(__file__).resolve())}
    for report in (native, client):
        for section in ('inputs', 'external', 'artifacts', 'tools', 'protected'):
            for name, digest in report.get(section, {}).items():
                assert sha(name) == digest, name
                assert name not in inputs or inputs[name] == digest, name
                inputs[name] = digest
    build = Path(native['build'])
    host = build / 'checked_avr_ipc_test.exe'
    assert str(host) in native['artifacts']
    if args.production_manifest:
        production = json.loads(args.production_manifest.read_text(encoding='utf-8-sig'))
        assert production['passed'] and production['productionMain'] and production['inputs'] == native['inputs']
        assert len(production['artifacts']) == 1
        for name, digest in production['artifacts'].items():
            assert sha(name) == digest, name
            host = Path(name)
            assert host.name == 'lasecsimul-core.exe'
            inputs[name] = digest
        inputs[str(args.production_manifest.resolve())] = sha(args.production_manifest)
    libraries = {kind: next(Path(p) for p in native['external']
                           if p.replace('\\', '/').endswith('build-' + kind + '/engine/lqemu-cpu-avr.dll'))
                 for kind in ('gcc', 'msvc')}
    test = ROOT / 'extension/out-test/src/mcu/checkedMcuFirmware.realCore.test.js'
    assert str(test) in client['artifacts']
    node = shutil.which('node')
    assert node
    inputs[str(Path(node))] = sha(node)
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    save(out / 'inputs.json', inputs)
    commands = []
    for model in ('atmega328p', 'atmega32u4'):
        for label, rate, kind in [(rate, rate, 'msvc') for rate in ('1', '1.5', '2', '2.5', '3', '0', 'switch')] + [('cross', '0', 'gcc')]:
            name = model + '-' + label
            env = dict(os.environ, LASECSIMUL_LQEMU_CLOCK='rational', LQEMU_AVR_REAL_HOST=str(host),
                       LQEMU_AVR_REAL_PROVIDER=str(libraries[kind]), LQEMU_AVR_REAL_DESCRIPTOR=str(native_dir / (model + '.lqchip')),
                       LQEMU_AVR_REAL_FIRMWARE=str(native_dir / (model + '.elf')), LQEMU_AVR_REAL_RATE=rate)
            env['LQEMU_AVR_REAL_STATE_OUT'] = str(out / (name + '-state.json'))
            selected = {key: value for key, value in env.items() if key.startswith('LQEMU_AVR_REAL_')}
            start = time.monotonic()
            with (out / (name + '.log')).open('wb') as log:
                result = subprocess.run([node, str(test)], cwd=ROOT / 'extension', env=env,
                                        stdout=log, stderr=subprocess.STDOUT, timeout=90)
            commands.append(dict(name=name, command=[node, str(test)], environment=selected,
                                 returncode=result.returncode, seconds=time.monotonic() - start))
            save(out / 'commands.json', commands)
            assert result.returncode == 0, name
    for name, digest in inputs.items():
        assert sha(name) == digest, name
    artifacts = {str(p): sha(p) for p in out.glob('*-state.json')}
    save(out / 'report.json', dict(passed=True, inputs=inputs, artifacts=artifacts, commands=commands, cases=len(commands),
                                   nativeEpochs=2 * len(commands), realCoreApplication=True,
                                   vscodeSurfaceMocked=True, productionMain=bool(args.production_manifest), throughputMeasured=False))
    print(json.dumps(dict(passed=True, output=str(out), nativeEpochs=2 * len(commands))))


if __name__ == '__main__':
    main()
