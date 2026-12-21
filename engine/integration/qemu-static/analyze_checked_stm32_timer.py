"""Audit timer/Core integration against independent exact input-cycle integrals.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import re
import zipfile
from collections import Counter
from fractions import Fraction
from pathlib import Path


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def ceil(value):
    return -(-value.numerator // value.denominator)


def timer_trace(run):
    text, origin = run['output'], run['origin']
    def line(name):
        match = re.search(r'^' + name + r'=(.*)$', text, re.M)
        assert match, name
        return match[1].strip()
    writes = [tuple(map(int, row)) for row in re.findall(r'(\d+):(\d+):(\d+)@(\d+),', line('timerWrites'))]
    clocks = [tuple(map(int, row)) for row in re.findall(r'(\d+):(\d+):(\d+):(\d+)@(\d+),', line('timerClocks'))]
    wakes = [tuple(map(int, row)) for row in re.findall(r'(\d+)@(\d+),', line('timerWakes'))]
    early = [tuple(map(int, row)) for row in re.findall(r'(\d+)@(\d+),', line('timerEarly'))]
    irqs = [tuple(map(int, row)) for row in re.findall(r'(\d+):(\d+)@(\d+),', line('timerIrqs'))]
    writes = [(t, r, v, at-origin) for t, r, v, at in writes]
    clocks = [(h, c, g, r, at-origin) for h, c, g, r, at in clocks]
    wakes = [(t, at-origin) for t, at in wakes]
    early = [(t, at-origin) for t, at in early]
    irqs = [(line, level, at-origin) for line, level, at in irqs]
    assert clocks[0] == (16000000, 0, 0, 0, 0)
    assert clocks[-1][0:4] == (168000000, 0x980a, 3, 0)
    assert all(a[-1] <= b[-1] for a, b in zip(clocks, clocks[1:]))
    assert clocks[-2][0] == clocks[-1][0] and (clocks[-2][1] ^ clocks[-1][1]) == 0xc00
    def kernel(row):
        hz, cfgr = row[:2]
        sysclk = (16000000, 8000000, 168000000)[(cfgr >> 2) & 3]
        ahb = (1,1,1,1,1,1,1,1,2,4,8,16,64,128,256,512)[(cfgr >> 4) & 15]
        assert Fraction(sysclk, ahb) == hz
        apb = (1,1,1,1,2,4,8,16)[(cfgr >> 10) & 7]
        return Fraction(hz * (1 if apb == 1 else 2), apb)
    def phase_at(now):
        phase = Fraction(0)
        for i, row in enumerate(clocks):
            start = row[-1]
            end = clocks[i+1][-1] if i+1 < len(clocks) else now
            if now <= start:
                break
            phase += (min(end, now)-start)*kernel(row)/10**9
            if now <= end:
                break
        return phase
    def when(target):
        phase = Fraction(0)
        for i, row in enumerate(clocks):
            start = row[-1]
            end = clocks[i+1][-1] if i+1 < len(clocks) else None
            rate = kernel(row)
            if end is None or phase + (end-start)*rate/10**9 >= target:
                return ceil(Fraction(start) + (target-phase)*10**9/rate)
            phase += (end-start)*rate/10**9
        raise AssertionError('no timer deadline')
    assert len(wakes) == 6 and len(irqs) == 12
    for timer in (2, 3):
        own = [(reg, value, at) for t, reg, value, at in writes if t == timer]
        psc = [(v, at) for reg, v, at in own if reg == 40]
        arr = [(v, at) for reg, v, at in own if reg == 44]
        control = [(v, at) for reg, v, at in own if reg == 0]
        assert len(psc) == len(arr) == 1 and [v for v, _ in control] == [1, 0]
        assert [(reg, v) for reg, v, _ in own if reg == 20] == [(20, 1)]
        start = control[0][1]
        assert all(gate == 3 and reset == 0 for _, _, gate, reset, at in clocks if at >= start)
        begin = phase_at(start)
        first = begin.numerator // begin.denominator
        period = (psc[0][0]+1)*(arr[0][0]+1)
        assert period == 160
        expected = [when(first + n*period) for n in (1, 2, 3)]
        actual = [at for t, at in wakes if t == timer]
        assert actual == expected, (timer, actual, expected)
        assert control[-1][1] > actual[-1]
        levels = [(level, at) for line, level, at in irqs if line == 26+timer]
        assert [level for level, _ in levels] == [1,0,1,0,1,0]
        for n in range(3):
            rising, falling = levels[n*2][1], levels[n*2+1][1]
            hclk = next(row[0] for row in reversed(clocks) if row[-1] <= rising)
            assert actual[n] <= rising <= actual[n]+ceil(Fraction(10**9, hclk))
            assert rising < falling < rising+1000
        for t, at in early:
            if t == timer:
                assert at not in actual and any(at < future for future in actual)
    assert early == [(3, 6873), (2, 8647)]
    assert 'timers=2 widths=32,16 updates=3,3 exceptions=44,45 retime=apb-only wfi=1' in text
    return {'writes': writes, 'clocks': clocks, 'wakes': wakes, 'early': early, 'irqs': irqs}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--output-prefix', type=Path, required=True)
    args = parser.parse_args()
    workspace = Path(__file__).resolve().parents[3]
    items, reports, frozen = {}, [], []
    retained = 0
    canonical = None
    final = None
    def inputs(dist, manifest, current=False):
        assert json.loads((dist/'prebuild-sources.json').read_text()) == manifest
        members = json.loads((dist/'prebuild-source-members.json').read_text())
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as archive:
            assert set(archive.namelist()) == set(members.values())
            for name, digest in manifest.items():
                assert hashlib.sha256(archive.read(members[name])).hexdigest() == digest, name
                if current:
                    assert sha(name) == digest, name
        for name in ('prebuild-sources.json', 'prebuild-source-members.json', 'prebuild-objects.json'):
            items[dist.name+'/'+name] = (dist/name).read_bytes()
        frozen.append({'path': str(dist/'prebuild-sources.zip'), 'sha256': sha(dist/'prebuild-sources.zip'), 'distributed': False})
    first = args.root/'arm-core-timer-first'
    failed = json.loads((first/'build-failure.json').read_text())
    assert not failed['passed'] and failed['stage'] == 'build' and failed['executedCases'] == 0
    assert sha(first/'build-12.log') == failed['buildLogSha256'] and 'error C2062' in (first/'build-12.log').read_text(errors='replace')
    inputs(first, failed['sourceBindings'])
    items[first.name+'/report.json'] = (first/'build-failure.json').read_bytes()
    for log in first.glob('*.log'):
        items[first.name+'/'+log.name] = log.read_bytes()
    for path in sorted(args.root.glob('arm-core-timer-*.json')):
        result = json.loads(path.read_text())
        if 'runs' not in result:
            continue
        dist = path.with_suffix('')
        is_final = path.stem == 'arm-core-timer-final'
        inputs(dist, result['sourceBindings'], is_final)
        assert sha(dist/'prebuild-sources.zip') == result['sourceZipSha256']
        items[dist.name+'/report.json'] = path.read_bytes()
        for log in dist.glob('*.log'):
            items[dist.name+'/'+log.name] = log.read_bytes()
        for artifact in [*result['executables'].values(), *result['timerInputs'].values(), *result['clockInputs'].values()]:
            assert sha(artifact['path']) == artifact['sha256']
        for name, digest in result['preserved'].items():
            assert sha(name) == digest, name
        before = json.loads((dist/'prebuild-objects.json').read_text())
        assert result['unchangedObjects'] == {name: digest for name, digest in before.items() if result['objects'].get(name) == digest}
        for i, run in enumerate(result['runs']):
            log = dist/f'case-{i}.log'
            assert sha(log) == run['logSha256'] and log.read_bytes().decode(errors='replace') == run['output']
            assert not run['timedOut']
            if not run['passed']:
                assert not is_final
                if path.stem == 'arm-core-timer-retry':
                    assert run['kind'] == 'timer' and run['returncode'] == 1 and 'timer requires APB1 kernel clock' in run['output']
                else:
                    assert path.stem == 'arm-core-timer-selected' and run['kind'] == 'timer' and run['returncode'] == 0xc0000409
            else:
                assert run['returncode'] == 0
                if run['kind'] == 'timer' and run['clock'] == 'rational' and run['mode'] == 'normal':
                    trace = timer_trace(run)
                    if canonical is None:
                        canonical = trace
                    assert canonical == trace
        if is_final:
            final = result
            assert result['passed'] and len(result['runs']) == 214
            assert Counter(r['kind'] for r in result['runs']) == {'timer':16,'timer-ip':1,'tick':1,'tick-oracle':1,'clock-ip':1,'clock':30,'frequency':14,'rcc-ip':1,'rcc':14,'exti-ip':1,'exti':14,'gpio-ip':1,'gpio':14,'cold':1,'file-mcu':16,'ipc':12,'mcu':18,'continuous':14,'driver':28,'session':14,'scheduler':1,'legacy-mcu':1}
            wanted = {('rational', rate, 'normal', origin) for rate in ('1','1.5','2','2.5','3','0') for origin in (0,1234)}
            wanted |= {('rational','0','stop',origin) for origin in (0,1234)} | {('legacy','0','normal',origin) for origin in (0,1234)}
            assert {(r['clock'],r['rate'],r['mode'],r['origin']) for r in result['runs'] if r['kind']=='timer'} == wanted
            for run in result['runs']:
                if run['kind'] == 'timer':
                    assert 'leases=retired' in run['output'] and 'RCU callbacks drained and thread joined; pending=0' in run['output']
                    if run['mode'] == 'stop':
                        assert 'stopBeforeUpdate=1 staleCallbacks=inert' in run['output']
                    if run['clock'] == 'legacy':
                        assert 'startup=unsupported' in run['output']
            for name, digest in result['objects'].items():
                assert sha(name) == digest, name
        retained += len(result['runs'])
        reports.append({'label': dist.name, 'passed': result['passed'], 'cases': len(result['runs']), 'sha256': sha(path)})
    assert final is not None
    model_reports = []
    for dist in sorted(args.root.glob('arm-timer-model-*')):
        if not dist.is_dir():
            continue
        path = dist/'report.json'
        result = json.loads(path.read_text())
        assert result['passed'] and all(c['returncode'] == 0 for c in result['commands'])
        for row in result['sourceBindings']:
            assert sha(dist/'inputs'/row['path']) == row['sha256']
            if dist.name == 'arm-timer-model-final':
                assert sha(workspace/row['path']) == row['sha256'], row['path']
        for artifact in result['artifacts']:
            assert sha(artifact['path']) == artifact['sha256']
        oracle = Path(result['oracle']['path'])
        assert sha(oracle) == result['oracle']['sha256'] and result['oracle']['cases'] == 1000
        assert 'checks=4016 failures=0' in (dist/'command-04.log').read_text()
        assert 'checks=193 failures=0' in (dist/'command-05.log').read_text()
        items[dist.name+'/report.json'] = path.read_bytes()
        items[dist.name+'/inputs.json'] = (dist/'inputs.json').read_bytes()
        items[dist.name+'/oracle.txt'] = oracle.read_bytes()
        for command in result['commands']:
            assert sha(dist/command['log']) == command['sha256']
            items[dist.name+'/'+command['log']] = (dist/command['log']).read_bytes()
        model_reports.append({'label': dist.name, 'passed': True, 'sha256': sha(path)})
    assert any(r['label']=='arm-timer-model-final' for r in model_reports)
    provider = json.loads((args.root/'arm-frequency-library.json').read_text())
    assert sha(provider['dll']) == provider['dllSha256'] == final['dllSha256']
    for name, digest in provider['sourceBindings'].items():
        assert sha(name) == digest, name
    items['provider/report.json'] = (args.root/'arm-frequency-library.json').read_bytes()
    dump_paths = sorted(Path('C:/Users/Administrator/AppData/Local/CrashDumps').glob('checked_stm32_timer_test.exe.*.dmp'))
    items['crash-metadata.json'] = json.dumps([{'path':str(p),'bytes':p.stat().st_size,'sha256':sha(p),'distributed':False} for p in dump_paths],indent=2).encode()
    compat = args.root/'arm-core-timer-old-compat'
    old = json.loads((compat/'report.json').read_text())
    assert old['passed'] and old['historicalProvider'] and len(old['runs']) == 2
    assert sha(old['dll']) == old['dllSha256'] and sha(old['executable']) == old['executableSha256']
    for i, run in enumerate(old['runs']):
        assert run['passed'] and run['returncode'] == 0 and sha(compat/f'case-{i}.log') == run['logSha256']
        assert 'startup=unsupported leases=retired' in run['output']
        items[f'old-provider/case-{i}.log'] = (compat/f'case-{i}.log').read_bytes()
    items['old-provider/report.json'] = (compat/'report.json').read_bytes()
    retained += 2
    items['analyzer.py'] = Path(__file__).read_bytes()
    archive = args.output_prefix.with_name(args.output_prefix.name+'-evidence.zip')
    assert not archive.exists()
    with zipfile.ZipFile(archive,'x',zipfile.ZIP_DEFLATED) as target:
        for name, data in items.items():
            target.writestr(name,data)
    summary = {'passed':True,'finalCoreCases':214,'newTimerCases':19,'regressions':195,'retainedCoreCases':retained,
               'reports':reports,'modelReports':model_reports,'oldProviderCases':2,'unchangedObjects':len(final['unchangedObjects']),
               'localFrozenInputs':frozen,'independentNormalizedTrace':canonical,'dllSha256':provider['dllSha256'],
               'archive':archive.name,'archiveSha256':sha(archive),'members':{name:hashlib.sha256(data).hexdigest() for name,data in items.items()},
               'limitations':['Internal-clock update/counter subset; no capture/compare/PWM/external/slave/TRGO/DMA',
                              'Core nanosecond boundaries and one-instruction-per-cycle experimental CPU cost; no silicon timing equivalence',
                              'No complete chip/reset/catalog/lifecycle/unload/license or sustained throughput acceptance']}
    args.output_prefix.with_name(args.output_prefix.name+'-campaign.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps({'passed':True,'retainedCoreCases':retained,'modelCampaigns':len(model_reports),'archiveBytes':archive.stat().st_size}))


if __name__ == '__main__':
    main()
