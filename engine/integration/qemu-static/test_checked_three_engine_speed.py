"""Real GHDL/PLC/F411 checked circuit, values and consumer fences across factors.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

from test_service_api import ROOT, save, sha, vc_environment
from test_context_retirement import verify as verify_native


def main():
    if not __debug__: raise SystemExit('Run without Python -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ['core-manifest', 'native-manifest', 'worker', 'output']:
        p.add_argument('--' + name, type=Path, required=True)
    p.add_argument('--cycles', type=int, choices=range(1,17), default=1)
    p.add_argument('--peers',type=int,choices=[1,2],default=1)
    p.add_argument('--audio',action='store_true',help='Native audio/scope/logic consumers with slow-reader retention')
    p.add_argument('--smoke',action='store_true',help='One service/Livre positive before the full factor matrix')
    p.add_argument('--vpi-report',type=Path,help='Verified private VPI build; default keeps the accepted installed module')
    p.add_argument('--reuse-core-client',action='store_true',help='Use the exact FPGA executable rebuilt and hashed by the supplied Core report')
    p.add_argument('--pair-candidate',type=Path,help='Verified private actual-main assembly: replace only its bridge object and VPI')
    a = p.parse_args(); out = a.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    assert not a.audio or (a.cycles==1 and a.peers==1),'audio lifecycle/cohorts need a separate extension'
    core = json.loads(a.core_manifest.read_text()); native = json.loads(a.native_manifest.read_text())
    assert core['passed'] and native['passed']; verify_native(native)
    assert all(group in core for group in ('inputs', 'protected', 'artifacts'))
    library = Path(native['provider']); assert sha(library) == native['providerSha256']
    source = ROOT / 'core/test/core/fpga/FpgaComponentRealGhdlTest.cpp'
    # These clients are outside the 80 common objects checked below. The idle
    # fixture has its own private GCC/MSVC build and strict query/activation gate.
    test_sources={source,ROOT/'core/test/core/mcu/CheckedCpuServiceIdleTest.cpp',
                  ROOT/'core/test/core/mcu/CheckedCpuServiceSchedulerTest.cpp'}
    delta = {str(f): {'acceptedSha256': core['inputs'][str(f)], 'currentSha256': sha(f)} for f in test_sources}

    def verify_core():
        for group in ['inputs', 'external', 'protected', 'tools', 'artifacts']:
            for f, h in core.get(group, {}).items():
                if group == 'inputs' and Path(f) in test_sources: continue
                assert sha(f) == h, f

    verify_core(); build = Path(core['build'] if 'build' in core else core['builds']['msvc']['path'])
    objects = sorted((build / 'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'))
    ninja = (build / 'build.ninja').read_text()
    # Finite campaign builds retain the same common object library while
    # emitting only their selected executables. Verify the actual linked
    # object set instead of requiring an unrelated group-test executable.
    target = next(name for name in ('checked_mcu_group_test', 'checked_xtensa_gpio_test', 'checked_xtensa_dual_mcu_test')
                  if 'build '+name+'.exe:' in ninja)
    section = ninja.split('build '+target+'.exe:')[1].split('\nbuild ')[0]
    expected = re.findall(r'CMakeFiles\\lasecsimul_test_common.dir\\[^ ]+\.obj', section.splitlines()[0])
    assert len(objects) == 80 and {str(f.relative_to(build)) for f in objects} == set(expected)
    candidate={}
    if a.pair_candidate:
        assert not a.reuse_core_client and not a.vpi_report
        candidate=json.loads(a.pair_candidate.read_text())
        assert candidate['passed'] and candidate['privateCandidate'] and not candidate['promoted']
        for group in ('inputs','protected','artifacts'):
            for name,digest in candidate[group].items():assert sha(name)==digest,name
        replacement=Path(candidate['sourceRoot']).parent/'GhdlArenaBridge.obj'
        assert sha(replacement)==candidate['artifacts'][str(replacement)]
        assert sum(f.name=='GhdlArenaBridge.cpp.obj' for f in objects)==1
        objects=[replacement if f.name=='GhdlArenaBridge.cpp.obj' else f for f in objects]
    archive = build / 'lqemu_checked_host.lib'
    env = vc_environment(); env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;' + env['PATH']
    for key in list(env):
        if key.startswith('LASECSIMUL_TEST_'): env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational', LASECSIMUL_LQEMU_IDLE_HORIZON='1', LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='0')
    ghdl = Path(shutil.which('ghdl', path=env['PATH'])); cc = Path(shutil.which('cl', path=env['PATH']))
    arm = Path(shutil.which('arm-none-eabi-gcc', path=env['PATH'])); original_vpi = ROOT / 'fpga/ghdl-vpi/build/win-x64/lasecsimul_vpi.dll'
    vpi=original_vpi
    reference = ROOT / 'docs/auditoria/execucao/r09-plc-fpga/manifesto.json'; accepted_fpga = json.loads(reference.read_text())
    assert sha(ghdl) in accepted_fpga['inputs'].values() and sha(original_vpi) in accepted_fpga['inputs'].values()
    custom_vpi={}
    if a.vpi_report:
        custom_vpi=json.loads(a.vpi_report.read_text())
        assert custom_vpi['passed'] and not custom_vpi['productionVpiOverwritten']
        for group in ('inputs','artifacts'):
            for name,digest in custom_vpi[group].items():assert sha(name)==digest,name
        vpi=Path(custom_vpi['vpi']);assert sha(vpi)==custom_vpi['vpiSha256']
        env['LASECSIMUL_TEST_VPI_LIBRARY']=str(vpi)
    if candidate:
        vpi=Path(candidate['vpi']);assert sha(vpi)==candidate['artifacts'][str(vpi)]
        env['LASECSIMUL_TEST_VPI_LIBRARY']=str(vpi)
    fixture = ROOT / 'engine/tests/fixtures/st_f411_core.S'
    inputs = {str(f.resolve()): sha(f) for f in [a.core_manifest, a.native_manifest, a.worker, reference, source, fixture,
              source.with_name('MixedAudioCapture.hpp'),source.with_name('NativeInstrumentCapture.hpp'),
              ghdl, cc, arm, vpi, archive, build / 'build.ninja', *objects, Path(__file__)]}
    inputs[str(original_vpi.resolve())]=sha(original_vpi)
    if a.vpi_report:inputs[str(a.vpi_report.resolve())]=sha(a.vpi_report)
    if candidate:
        inputs[str(a.pair_candidate.resolve())]=sha(a.pair_candidate)
        inputs.update(candidate['inputs']);inputs.update(candidate['artifacts'])
    commands = []; artifacts = {}; rows = []
    save(out / 'inputs.json', inputs)
    shutil.copyfile(source, out / 'FpgaComponentRealGhdlTest.cpp.txt')
    own=out/'own-sources';own.mkdir()
    for path in (source,source.with_name('MixedAudioCapture.hpp'),source.with_name('NativeInstrumentCapture.hpp'),Path(__file__).resolve()):
        shutil.copy2(path,own/path.name)

    def run(name, cmd, *, expected_code=0, local_env=env, timeout=180):
        cmd = list(map(str, cmd))
        started=time.perf_counter()
        with (out / (name + '.log')).open('wb') as log:
            r = subprocess.run(cmd, env=local_env, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT, timeout=timeout)
        commands.append(dict(name=name, command=cmd, returncode=r.returncode, expected=expected_code,elapsedSeconds=time.perf_counter()-started))
        save(out / 'commands.json', commands); assert r.returncode == expected_code, name
        return (out / (name + '.log')).read_text(encoding='utf-8', errors='replace')

    project = out / 'project'; project.mkdir(); q = lambda f: '"' + Path(f).resolve().as_posix() + '"'
    includes = [ROOT / f for f in ['core/src', 'core/include', 'engine/cpu/include', 'engine/core/include',
                                  'engine/chips/include', 'core/build/_deps/eigen-src', 'core/build/_deps/nlohmann_json-src/include']]
    cmake = '\n'.join(['cmake_minimum_required(VERSION 3.20)', 'project(CheckedMixed CXX)', 'set(CMAKE_CXX_STANDARD 20)',
             'add_executable(mixed ' + ' '.join(q(f) for f in [source, *objects]) + ')',
             'target_compile_options(mixed PRIVATE /EHsc)',
             'target_compile_definitions(mixed PRIVATE NOMINMAX LASECSIMUL_TEST_PLC_WORKER_HELLO_BINARY=' + q(a.worker) + ')',
             'target_include_directories(mixed PRIVATE ' + ' '.join(map(q, includes)) + ')',
             'target_link_libraries(mixed PRIVATE ' + q(archive) + ')']) + '\n'
    (project / 'CMakeLists.txt').write_bytes(cmake.encode())
    if a.reuse_core_client:
        exe=build/'fpga_component_real_ghdl_test.exe'
        assert sha(exe)==core['artifacts'][str(exe)]
        assert a.worker.resolve()==(build/'plc_worker_driver_hello.exe').resolve()
        for f in (source,source.with_name('MixedAudioCapture.hpp'),source.with_name('NativeInstrumentCapture.hpp')):
            assert sha(f)==core['inputs'][str(f)],f
        commands.append(dict(name='reuse-core-client',command=[],returncode=0,expected=0,path=str(exe),sha256=sha(exe)))
        save(out/'commands.json',commands)
    else:
        run('configure', ['cmake', '-S', project, '-B', out / 'build', '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_CXX_COMPILER=' + str(cc)])
        run('build', ['cmake', '--build', out / 'build', '--parallel', '2'])
        exe = out / 'build/mixed.exe'
    artifacts[str(exe)] = sha(exe)
    descriptor = out / 'stm32f411ce.lqchip'
    run('descriptor', [sys.executable, ROOT / 'engine/tools/compile_chip.py', ROOT / 'engine/chips/stm32f411ce.xml', '--format', '3', '--output', descriptor])
    broken = out / 'broken-echo.S'; text = fixture.read_text(); anchor = '    str r1, [r2, #24]'; assert text.count(anchor) == 1
    broken.write_bytes(text.replace(anchor, '    nop /* deliberate missing PC13 output */').encode())
    firmwares=[('normal',fixture),('broken',broken)]
    if a.peers==2:
        signature='    ldr r1, =0x411ce';assert text.count(signature)==1
        peer=out/'peer-echo.S';peer.write_bytes(text.replace(signature,'    ldr r1, =0x411cf').encode())
        broken_peer=out/'broken-peer-echo.S';broken_peer.write_bytes(peer.read_text().replace(anchor,'    nop /* deliberate missing peer PC13 output */').encode())
        firmwares += [('peer',peer),('broken-peer',broken_peer)]
        artifacts.update({str(peer):sha(peer),str(broken_peer):sha(broken_peer)})
    for name, src in firmwares:
        firmware = out / (name + '.elf')
        run('firmware-' + name, [arm, '-mcpu=cortex-m4', '-mthumb', '-nostdlib', '-Wl,--build-id=none,-Ttext=0x08000000,-e,reset', src, '-o', firmware])
        artifacts[str(firmware)] = sha(firmware)
    artifacts[str(descriptor)] = sha(descriptor)

    def case(mode, factor, dynamic=False, negative=False, broken_peer=False):
        current = dict(env, LASECSIMUL_TEST_MIXED_CHECKED=mode, LASECSIMUL_TEST_MIXED_MCU_RATE=str(factor),
                  LASECSIMUL_TEST_MIXED_MCU_DYNAMIC=str(int(dynamic)), LASECSIMUL_TEST_CONSUMER_FENCE='0' if a.audio and not negative else '1',
                  LASECSIMUL_TEST_CHECKED_LIBRARY=str(library), LASECSIMUL_TEST_CHECKED_DESCRIPTOR=str(descriptor),
                  LASECSIMUL_TEST_MIXED_MCU_FIRMWARE=str(out / ('broken.elf' if negative and not broken_peer else 'normal.elf')))
        if a.audio and not negative:current['LASECSIMUL_TEST_MIXED_AUDIO']='1'
        if a.cycles>1: current['LASECSIMUL_TEST_MIXED_CHECKED_CYCLES']=str(a.cycles)
        if a.peers==2:
            current.update(LASECSIMUL_TEST_MIXED_CHECKED_PEERS='2',
                LASECSIMUL_TEST_MIXED_PEER_FIRMWARE=str(out/('broken-peer.elf' if broken_peer else 'peer.elf')))
        name = mode + '-' + str(factor) + ('-switch' if dynamic else '') + ('-negative' if negative else '') + ('-peer' if broken_peer else '')
        text = run(name, [exe], expected_code=1 if negative else 0, local_env=current, timeout=300 if a.audio else 120)
        assert 'PULADO' not in text and 'quarantined' not in text and 'shutdown failed' not in text
        if negative:
            assert 'samples[i].plcAcknowledged == samples[i].plcOutput' in text, text[-2000:]
            return dict(name=name, detected=True,brokenPeer=1 if broken_peer else 0)
        assert 'MCU_MIXED_DONE' in text and 'MCU_MIXED_CHECKED mode=' + mode in text
        samples = [dict(zip(['t', 'count', 'comb', 'scan', 'plc', 'ack', 'mcu'], map(int, values))) for values in re.findall(
                   r'MCU_MIXED_SAMPLE .*? t=(\d+) count=(\d+) comb=(\d) scan=(\d+) plc=(\d) ack=(\d) mcu=(\d)', text)]
        fences = [dict(zip(['limit', 'core', 'position'], map(int, v))) for v in re.findall(
                  r'CHECKED_CONSUMER_FENCE limit=(\d+) core=(\d+) position=(\d+) commands=1 paused=1', text)]
        audio=a.audio and not negative
        assert len(samples) == 8*a.cycles and len(fences) == (0 if audio else 2*a.cycles)
        assert all(samples[i:i+8]==samples[:8] for i in range(0,len(samples),8))
        assert [f['limit'] for f in fences] == ([] if audio else [50000000, 250000000]*a.cycles)
        assert all(f['limit'] == f['core'] and f['position'] <= f['limit'] for f in fences)
        assert text.count('MCU_CONSUMER_STOP t=805000001 now=805000001 stopped=1')==(0 if audio else a.cycles)
        audio_traces=[dict(kind=k,rows=int(n),first=int(f),last=int(l),sha256=h) for k,n,f,l,h in re.findall(
            r'MIXED_AUDIO_TRACE kind=(\w+) rows=(\d+) first=(\d+) last=(\d+) sha=([0-9a-f]{64})',text)]
        if audio:
            assert [t['kind'] for t in audio_traces]==['audio','scope','logic']
            assert audio_traces[0]['rows']==38641 and audio_traces[0]['first']==0 and audio_traces[0]['last']==805000000
            assert all(t['rows']==8051 and t['first']==0 and t['last']==805000000 for t in audio_traces[1:])
            assert re.search(r'MIXED_AUDIO_DONE rate=48000 rows=38641 holds=([4-9]|[1-9]\d+) fastSlowEqual=1 pause=1 stopSealed=1 finalBytes=1',text)
        else:assert not audio_traces
        restarts=[dict(epoch=int(e),execution=int(x),generation=int(g)) for e,x,g in re.findall(
                  r'CHECKED_MIXED_RESTART epoch=(\d+) execution=(\d+) generation=(\d+) owner=stable leases=retired origin=zero',text)]
        if a.cycles>1:
            assert len(restarts)==a.cycles and [r['epoch'] for r in restarts]==list(range(1,a.cycles+1))
            assert len({r['execution'] for r in restarts})==a.cycles and all(r['execution'] for r in restarts)
            assert all(x['generation']<y['generation'] for x,y in zip(restarts,restarts[1:]))
        else: assert not restarts
        peer_samples=[dict(t=int(t),output=int(v)) for t,v in re.findall(r'CHECKED_PEER_SAMPLE t=(\d+) output=(\d)',text)]
        peer_fences=[dict(limit=int(l),core=int(c),position=int(p)) for l,c,p in re.findall(
            r'CHECKED_PEER_FENCE limit=(\d+) core=(\d+) position=(\d+) paused=1',text)]
        if a.peers==2:
            assert peer_samples==[dict(t=s['t'],output=s['plc']) for s in samples]
            assert len(peer_fences)==2*a.cycles and [f['limit'] for f in peer_fences]==[50000000,250000000]*a.cycles
            assert all(f['limit']==f['core'] and f['position']<=f['limit'] for f in peer_fences)
            assert text.count('CHECKED_PEER_STOP first=retired second=independent both=retired time=805000001')==a.cycles
            generations=list(map(int,re.findall(r'CHECKED_PEER_RAM generation=(\d+) exti0=1 input=1 signature=411cf independent=1',text)))
            assert len(generations)==a.cycles and all(generations) and generations==sorted(set(generations))
        else:assert not peer_samples and not peer_fences
        return dict(name=name, mode=mode, factor=factor, dynamic=dynamic, samples=samples, fences=fences, restarts=restarts,
                    peerSamples=peer_samples,peerFences=peer_fences,audioTraces=audio_traces,processWallSeconds=commands[-1]['elapsedSeconds'],passed=True)

    modes=['service'] if a.smoke or a.cycles>1 or a.peers==2 else ['exclusive','service']
    negatives = [case(mode, 0, negative=True) for mode in modes]
    if a.peers==2:negatives.append(case('service',0,negative=True,broken_peer=True))
    for mode in modes:
        for factor, dynamic in ([(0,False)] if a.smoke else [(r, False) for r in [1, 1.5, 2, 2.5, 3, 0]] + [(1, True)]):
            rows.append(case(mode, factor, dynamic)); save(out / 'runs.json', rows)
    assert all(r['samples'] == rows[0]['samples'] for r in rows)
    if a.audio:assert all(r['audioTraces']==rows[0]['audioTraces'] for r in rows)
    # Exercise the unchanged no-MCU FPGA/PLC cases on the same newly linked client.
    text = run('fpga-plc-regression', [exe], timeout=240)
    assert 'PULADO' not in text and 'FPGA_PLC_PACING' in text and 'FPGA_PACING' in text
    verify_core(); verify_native(native)
    for f, h in {**inputs, **artifacts}.items(): assert sha(f) == h, f
    save(out / 'report.json', dict(passed=True, inputs=inputs, artifacts=artifacts, commands=commands, rows=rows,
         negatives=negatives, coreTestOnlySourceDelta=delta, coreObjectsReused=79 if candidate else 80,
         candidateBridgeObjects=1 if candidate else 0,candidatePairReport=str(a.pair_candidate.resolve()) if candidate else None,cycles=a.cycles,peers=a.peers,
         samples=8*len(rows)*a.cycles, fences=0 if a.audio else 2*len(rows)*a.cycles,audio=a.audio,smoke=a.smoke,
         peerSamples=8*len(rows)*a.cycles if a.peers==2 else 0,peerFences=2*len(rows)*a.cycles if a.peers==2 else 0,
         workerReused=True,coreClientReused=a.reuse_core_client, vpiReused=not bool(a.vpi_report or candidate),customVpiReport=str(a.vpi_report.resolve()) if a.vpi_report else None,
         scope='Real GHDL/PLC and one/two checked F411; optional native audio/scope/logic consumers; no browser/audio playback, sustained throughput, hardware or long soak acceptance'))
    print(json.dumps(dict(passed=True, output=str(out), cases=len(rows), cycles=a.cycles,peers=a.peers, samples=8*len(rows)*a.cycles, fences=0 if a.audio else 2*len(rows)*a.cycles)))


if __name__ == '__main__': main()
