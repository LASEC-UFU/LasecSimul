#!/usr/bin/env python3
"""Check host-rate limiting and wide timer observations without rewriting history.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import hashlib
import json
from pathlib import Path
import zipfile

ROOT=Path(__file__).resolve().parents[3]
RESULTS=Path(__file__).with_name('results')
PREFIX='2026-12-21-arm-core-ptimer-'

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    names=('wide-final-baseline','wide-final-trace','wide-final-host',
        'wide-final-range','wide-final-host-control','wide-final-range-control',
        'final-reference','host-first-reference','range-first-reference',
        'host-first-owned','range-first-owned','wide-core','wide-state','wide-safety')
    reports={}
    for name in names:
        path=RESULTS/(PREFIX+name+'.json');data=json.loads(path.read_text())
        assert data['passed'],name
        if 'sourceSnapshot' in data:
            archive=Path(data['sourceSnapshot'])
            assert sha(archive)==data['sourceSnapshotSha256']
            with zipfile.ZipFile(archive) as z:
                archived={hashlib.sha256(z.read(n)).hexdigest() for n in z.namelist()}
            assert set(data['sourceBindings'].values())<=archived
        else:
            dist=Path(data['runs'][0]['command'][0]).parent
            for source,digest in data['sourceBindings'].items():
                assert sha(dist/'source-snapshot'/Path(source).name)==digest,source
            assert sha(dist/'core-test.exe')==data['executableSha256']
            assert sha(dist/'core-test.map')==data['linkMapSha256']
        reports[name]=data
    identity=reports['wide-final-baseline']['baseIdentity']
    assert all(r['baseIdentity']==identity for r in reports.values())
    baseline=reports['wide-final-baseline']
    assert baseline['cases']==576 and baseline['failed']==0 and not baseline['reference']
    stdout=lambda name:reports[name]['runs'][0]['stdout']
    for candidate,reference,lines,marker in (
        ('wide-final-trace','final-reference',4311,'PTIMER_TRACE_DONE cases=144'),
        ('wide-final-host','host-first-reference',3385,'PTIMER_TRACE_DONE cases=144'),
        ('wide-final-range','range-first-reference',1921,'PTIMER_RANGE_DONE cases=240')):
        assert reports[reference]['reference']
        assert stdout(candidate)==stdout(reference)
        assert len(stdout(candidate).splitlines())==lines
        assert stdout(candidate).endswith(marker+'\n')
    assert reports['wide-final-host']['hostTimer']
    assert reports['wide-final-range']['rangeTrace']
    assert stdout('wide-final-host-control')!=stdout('host-first-reference')
    assert stdout('wide-final-range-control')!=stdout('range-first-reference')
    assert reports['wide-final-host-control']['fault']=='host-limit'
    assert reports['wide-final-range-control']['fault']=='wide-precision'
    assert stdout('host-first-owned')!=stdout('host-first-reference')
    assert stdout('range-first-owned')!=stdout('range-first-reference')
    safety=reports['wide-safety']
    assert safety['safety'] and not safety['reference'] and not safety['traceEquivalenceNotChecked']
    assert stdout('wide-safety').endswith('PTIMER_SAFETY_DONE cases=8\n')
    assert stdout('wide-safety').count(' passed\n')==8
    own=ROOT/'engine/cpu/tcg/ptimer_owned.c'
    for name in ('wide-final-baseline','wide-final-trace','wide-final-host',
                 'wide-final-range','wide-core','wide-state','wide-safety'):
        assert reports[name]['sourceBindings'][str(own)]==sha(own)
    for name,guest in (('wide-core',16),('wide-state',17)):
        core=reports[name]
        assert core['ownedPtimer'] and core['releaseRuntime'] and core['chipConfig']
        assert core['restoreCore']==(name=='wide-core')
        assert {r['clock'] for r in core['runs']}=={'legacy','rational'}
        for r in core['runs']:
            assert r['passed'] and f'guest={guest} mmio=4 irq=1 reset=1' in r['output']
        assert not any(core['replacedPtimer'] in str(arg) for arg in core['linkCommand'])
    output=RESULTS/(PREFIX+'wide-campaign.json')
    result=dict(passed=True,basicCases=576,transactionScenarios=144,
        hostLimitedScenarios=144,wideScenarios=240,ownedOverflowCases=8,controlsDetected=['host-limit','wide-precision'],
        reports={name:sha(RESULTS/(PREFIX+name+'.json')) for name in names},
        implementationSha256=sha(own),analyzerSha256=sha(Path(__file__)),
        scope='Private MCU timer: observed host limiter and representable wide integer/fractional domains, two real Core restore paths/two clock modes. Wide matrix deliberately excludes reference signed fractional overflow. No full input-domain proof, general native migration, production replacement, speed acceptance or license clearance.')
    output.write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: 576 cases; 144+144+240 exact scenarios; eight safety cases; two controls; Core v2/v3')

if __name__=='__main__':
    main()
