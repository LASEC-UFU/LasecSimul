"""Verify two M3 and mixed M3/M4 service graphs with the existing Core oracle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
from test_service_api import ROOT, sha, save, vc_environment
from test_context_retirement import verify as verify_native


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'images', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    native = json.loads(args.native.read_text()); images = json.loads(args.images.read_text())
    assert native['passed'] and images['passed'] and native['providerSha256'] == images['providerSha256']
    verify_native(native)
    out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    source = ROOT/'core/test/core/mcu/CheckedCpuServiceTest.cpp'
    cpp = ['core/src/mcu/lqemu/CheckedCpuSession.cpp', 'core/src/mcu/lqemu/CheckedCpuService.cpp']
    inputs = {str(ROOT/name): sha(ROOT/name) for name in cpp+['engine/chips/sam3x8e-core.xml', 'engine/tools/compile_chip.py']}
    for path in (source, Path(__file__).resolve(), args.native.resolve(), args.images.resolve()):
        inputs[str(path)] = sha(path)
    inputs.update(images['artifacts'])
    for path, digest in images['inputs'].items():
        assert sha(path) == digest, path
    for folder in ('core/src/mcu/lqemu', 'engine/cpu/include/lqemu'):
        for path in (ROOT/folder).glob('*.h*'):
            inputs[str(path)] = sha(path)
    env = dict(os.environ); env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    generated, artifacts, commands, rows = {}, {}, [], []
    def run(name, command, current=env):
        command = list(map(str, command))
        result = subprocess.run(command, cwd=ROOT, env=current, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)
        log = out/(name+'.log'); log.write_bytes(result.stdout)
        commands.append(dict(name=name, command=command, returncode=result.returncode, log=log.name, logSha256=sha(log)))
        save(out/'commands.json', commands)
        assert result.returncode == 0, (name, result.stdout[-2500:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')
    tree = ET.parse(ROOT/'engine/chips/sam3x8e-core.xml')
    tree.getroot().set('name', 'm4-laboratory-cohort-control')
    tree.getroot().find('cpu').set('model', 'cortex-m4f')
    tree.getroot().find('cpu').set('architecture', 'armv7em')
    xml = out/'m4.xml'; tree.write(xml, encoding='utf-8')
    m4 = out/'m4.lqchip'
    run('m4-descriptor', [sys.executable, ROOT/'engine/tools/compile_chip.py', xml, '--output', m4, '--format', '3'])
    generated[str(xml)] = sha(xml); artifacts[str(m4)] = sha(m4)
    m3 = args.images.resolve().parent/'4000000.lqchip'
    anchor = 'auto service=std::make_shared<CheckedCpuService>(std::filesystem::path(argv[1]),std::vector<CheckedCpuService::Core>{{"cortex-m4f",descriptor},{"cortex-m4f",descriptor}});'
    original = source.read_text(); assert original.count(anchor) == 1
    for compiler in ('gcc', 'msvc'):
        current = dict(env) if compiler == 'gcc' else vc_environment()
        for key in list(current):
            if key.startswith(('LQEMU_TEST_', 'LASECSIMUL_TEST_', 'LASECSIMUL_LQEMU_')):
                current.pop(key)
        current['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;'+current['PATH']
        current['LASECSIMUL_LQEMU_CLOCK'] = 'rational'
        cc = shutil.which('g++' if compiler == 'gcc' else 'cl', path=current['PATH']); inputs[cc] = sha(cc)
        for label, first, second, left, right in (
                ('m3-m3', 'cortex-m3', 'cortex-m3', m3, m3),
                ('m4-m3', 'cortex-m4f', 'cortex-m3', m4, m3),
                ('m3-m4', 'cortex-m3', 'cortex-m4f', m3, m4)):
            directory = out/(compiler+'-'+label); directory.mkdir()
            private = directory/'cohort.cpp'
            replacement = ('CHECK(argc==5);std::ifstream peerFile(std::filesystem::path(argv[4]),std::ios::binary);'
                'std::vector<uint8_t> peerDescriptor((std::istreambuf_iterator<char>(peerFile)),{});CHECK(!peerDescriptor.empty());'
                'auto service=std::make_shared<CheckedCpuService>(std::filesystem::path(argv[1]),'
                'std::vector<CheckedCpuService::Core>{{"'+first+'",descriptor},{"'+second+'",peerDescriptor}});')
            private.write_text(original.replace(anchor, replacement), encoding='utf-8', newline='\n')
            generated[str(private)] = sha(private); exe = directory/'cohort.exe'
            includes = [ROOT/name for name in ('core/src', 'core/include', 'engine/cpu/include')]
            if compiler == 'gcc':
                command = [cc, '-std=c++20', '-O2', '-static', '-municode', *['-I'+str(path) for path in includes],
                    *[ROOT/name for name in cpp], private, '-o', exe]
            else:
                command = [cc, '/nologo', '/std:c++20', '/EHsc', '/O2', *['/I'+str(path) for path in includes],
                    *[ROOT/name for name in cpp], private, '/Fe'+str(exe), '/Fo'+str(directory)+'/']
            run('build-'+compiler+'-'+label, command, current)
            artifacts[str(exe)] = sha(exe)
            for mode in ('normal', 'frontier', 'throw'):
                name = compiler+'-'+label+'-'+mode
                text = run(name, [exe, native['provider'], left, mode, right], current)
                assert 'CORE_SERVICE sessions=65 cores=2 reusable=1 mappingsReleased=1' in text
                assert 'SERVICE_TIME rational=1 samples=258 generationChecked=64 outputPreserved=1 ownerRefused=1 readOnly=1' in text
                assert 'quarantined' not in text and 'shutdown failed' not in text
                rows.append(dict(name=name, compiler=compiler, models=[first, second], mode=mode, sessions=65,
                    passed=True, log=name+'.log', logSha256=sha(out/(name+'.log'))))
                save(out/'runs.json', rows)
    verify_native(native)
    for path, digest in {**inputs, **generated, **artifacts}.items():
        assert sha(path) == digest, path
    save(out/'report.json', dict(passed=True, inputs=inputs, generated=generated, artifacts=artifacts, commands=commands,
        rows=rows, processes=len(rows), logicalSessions=sum(row['sessions'] for row in rows), fixedCommonClockHz=4000000,
        ownOracleReused=True, originalOracleSha256=sha(source), providerSha256=native['providerSha256'],
        independentClockAcceptance=False, arduinoDueAcceptance=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, output=str(out), processes=len(rows))))


if __name__ == '__main__':
    main()
