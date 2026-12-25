# SPDX-License-Identifier: GPL-3.0-or-later
"""Private, bounded-poll experiment; does not modify the installed Core/VPI."""
import argparse
import json
from pathlib import Path
import re
import shlex
import shutil
import statistics
import subprocess
from test_service_api import ROOT, sha, save, vc_environment


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', type=Path, required=True)
    a = p.parse_args(); out = a.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    source = out / 'source'; source.mkdir()
    env = vc_environment(); env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;' + env['PATH']
    for key in list(env):
        if key.startswith(('LASECSIMUL_TEST_', 'LASECSIMUL_FPGA_')): env.pop(key)
    inputs, artifacts, commands, rows = {}, {}, [], []
    names = ['GhdlBackend', 'GhdlProcessManager', 'FpgaPortMapper', 'GhdlArenaBridge']
    originals = [ROOT / ('core/src/fpga/' + name + '.cpp') for name in names]
    originals += [ROOT / 'fpga/ghdl-vpi/lasecsimul_vpi.c', ROOT / 'engine/tests/fpga_roundtrip_benchmark.cpp',
                  ROOT / 'core/test/core/fpga/GhdlArenaBridgeTest.cpp', Path(__file__).resolve(), Path(__file__).with_name('test_service_api.py')]
    for file in originals:
        inputs[str(file)] = sha(file); shutil.copy2(file, source / file.name)
    bridge = (source / 'GhdlArenaBridge.cpp').read_text(encoding='utf-8')
    anchor = 'void GhdlArenaBridge::waitForReply() const {\n'
    assert bridge.count(anchor) == 1
    candidate = source / 'bounded-bridge.cpp'
    candidate.write_text(bridge.replace(anchor, anchor + '''#if defined(_WIN32)
    if (m_transport) {
        for (unsigned spin = 0; spin < 128; ++spin) {
            if (std::atomic_ref<uint64_t>(m_transport->replySeq).load(std::memory_order_acquire) == m_transport->commandSeq) return;
            YieldProcessor();
        }
    }
#endif
'''), encoding='utf-8', newline='\n')
    vpi = (source / 'lasecsimul_vpi.c').read_text(encoding='utf-8')
    assert vpi.count('sleepBriefly(void)') == 2 and vpi.count('sleepBriefly();') == 1
    vpi = vpi.replace('sleepBriefly(void)', 'sleepBriefly(uint64_t lastSeenCommandSeq)').replace('sleepBriefly();', 'sleepBriefly(lastSeenCommandSeq);')
    anchor = '    if(g_arena.commandEvent && WaitForSingleObject'
    assert vpi.count(anchor) == 1
    vpi = vpi.replace(anchor, '''    for (unsigned spin = 0; spin < 128; ++spin) {
        if (__atomic_load_n(&g_arena.transport->commandSeq, __ATOMIC_ACQUIRE) != lastSeenCommandSeq) return;
        YieldProcessor();
    }
''' + anchor)
    (source / 'bounded-vpi.c').write_text(vpi, encoding='utf-8', newline='\n')
    for file in source.iterdir(): inputs[str(file)] = sha(file)
    def run(name, command, expected=0):
        log = out / (name + '.log'); command = list(map(str, command))
        with log.open('wb') as stream:
            result = subprocess.run(command, cwd=ROOT, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=180)
        commands.append(dict(name=name, command=command, returncode=result.returncode, log=log.name, sha256=sha(log)))
        save(out / 'commands.json', commands)
        text = log.read_text(encoding='utf-8', errors='replace')
        assert result.returncode == expected, (name, text[-2500:])
        return text
    cc = Path(shutil.which('cl', path=env['PATH'])); gcc = Path(shutil.which('gcc', path=env['PATH'])); ghdl = Path(shutil.which('ghdl', path=env['PATH']))
    for file in (cc, gcc, ghdl): inputs[str(file)] = sha(file)
    cflags = shlex.split(run('vpi-cflags', [ghdl, '--vpi-cflags']).strip(), posix=False)
    ldflags = shlex.split(run('vpi-ldflags', [ghdl, '--vpi-ldflags']).strip(), posix=False)
    library = Path(run('vpi-library', [ghdl, '--vpi-library-dir']).strip()) / 'libghdlvpi.dll'
    inputs[str(library)] = sha(library); shutil.copy2(library, out / library.name)
    for name, file in (('event', source / 'lasecsimul_vpi.c'), ('bounded', source / 'bounded-vpi.c')):
        dll = out / (name + '.dll')
        run('compile-vpi-' + name, [gcc, *cflags, '-I', ROOT / 'core/include', '-Wall', '-O2', '-static-libgcc', '-o', dll, file, *ldflags])
        artifacts[str(dll)] = sha(dll)
    objects = {}
    files = {name: source / (name + '.cpp') for name in names}
    files.update(bounded=candidate, benchmark=source / 'fpga_roundtrip_benchmark.cpp', arena=source / 'GhdlArenaBridgeTest.cpp')
    for name, file in files.items():
        obj = out / (name + '.obj')
        text = run('compile-' + name, [cc, '/nologo', '/std:c++20', '/EHsc', '/O2', '/MD', '/showIncludes',
                    '/I' + str(ROOT / 'core/include'), '/I' + str(ROOT / 'core/src'), '/I' + str(ROOT / 'core/src/fpga'), '/c', file, '/Fo' + str(obj)])
        for line in text.splitlines():
            match = re.match(r'Note: including file:\s+(.*)', line)
            if match: inputs[str(Path(match[1].strip()).resolve())] = sha(match[1].strip())
        objects[name] = obj; artifacts[str(obj)] = sha(obj)
    for name, bridge in (('event', 'GhdlArenaBridge'), ('bounded', 'bounded')):
        exe = out / (name + '.exe')
        run('link-' + name, [cc, '/nologo', '/Fe' + str(exe), *[objects[n] for n in ('GhdlBackend', 'GhdlProcessManager', 'FpgaPortMapper', 'benchmark', bridge)]])
        artifacts[str(exe)] = sha(exe)
    arena = out / 'bounded-arena.exe'
    run('link-arena', [cc, '/nologo', '/Fe' + str(arena), objects['bounded'], objects['arena']])
    assert 'Todos os testes passaram.' in run('arena-regressions', [arena])
    artifacts[str(arena)] = sha(arena)
    combinations = [('event', 'event'), ('bounded', 'event'), ('event', 'bounded'), ('bounded', 'bounded')]
    for core, vpi in combinations:
        name = 'negative-' + core + '-' + vpi
        text = run(name, [out / (core + '.exe'), out / (vpi + '.dll'), out / (name + '-work'), 256, 'broken'], 1)
        assert 'reply.outputChanges[0].portIndex' in text
    for round in range(7):
        order = combinations[round % 4:] + combinations[:round % 4]
        if round % 2: order = order[::-1]
        for core, vpi in order:
            name = f'round-{round}-{core}-{vpi}'
            text = run(name, [out / (core + '.exe'), out / (vpi + '.dll'), out / (name + '-work'), 4096])
            result = json.loads(next(line.split('=', 1)[1] for line in text.splitlines() if line.startswith('fpgaRoundtrip=')))
            assert result['passed'] and result['commands'] == 4096 and result['finalVirtualNs'] == 4160 and result['exactReplies'] and result['affinityRestored'] and result['stopped']
            rows.append(dict(round=round, core=core, vpi=vpi, **result)); save(out / 'runs.json', rows)
    for file, digest in {**inputs, **artifacts}.items(): assert sha(file) == digest, file
    stats = {core + '-' + vpi: {'medianWallSeconds': statistics.median(row['wallSeconds'] for row in rows if (row['core'], row['vpi']) == (core, vpi)),
                               'medianClientCpuNs': statistics.median(row['clientCpuNs'] for row in rows if (row['core'], row['vpi']) == (core, vpi))} for core, vpi in combinations}
    save(out / 'report.json', dict(passed=True, inputs=inputs, artifacts=artifacts, commands=commands, rows=rows, statistics=stats,
                                  boundedIterations=128, promoted=False, realApplicationMeasured=False, compilerJobs=1, testsSequential=True, negativeControls=4))
    print(json.dumps(dict(passed=True, statistics=stats)))


if __name__ == '__main__': main()
