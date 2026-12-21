#!/usr/bin/env python3
"""Check the private timer campaign, including failing controls.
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
    reports={}
    for name in ('final-baseline','final-rounding','final-fraction',
                 'final-transaction','final-trace','final-reference','native-third'):
        path=RESULTS/(PREFIX+name+'.json')
        data=json.loads(path.read_text());reports[name]=data
        assert data['baseIdentity']==reports['final-baseline']['baseIdentity']
        if 'sourceSnapshot' in data:
            archive=Path(data['sourceSnapshot'])
            assert sha(archive)==data['sourceSnapshotSha256']
            with zipfile.ZipFile(archive) as z:
                archived={hashlib.sha256(z.read(n)).hexdigest() for n in z.namelist()}
            assert set(data['sourceBindings'].values())<=archived
        else:
            for filename,digest in data['sourceBindings'].items():
                assert sha(Path(filename))==digest,filename
        reports[name]['reportSha256']=sha(path)
    baseline=reports['final-baseline']
    assert baseline['passed'] and baseline['cases']==576 and baseline['failed']==0
    assert reports['final-rounding']['failed']==168
    assert reports['final-fraction']['failed']==48
    trace=reports['final-trace'];reference=reports['final-reference']
    assert trace['passed'] and reference['passed'] and reference['reference']
    stdout=trace['runs'][0]['stdout']
    assert stdout==reference['runs'][0]['stdout']
    assert stdout.endswith('PTIMER_TRACE_DONE cases=144\n')
    assert len(stdout.splitlines())==4311
    control=reports['final-transaction']
    assert control['passed'] and control['fault']=='transaction'
    assert control['runs'][0]['stdout']!=stdout
    core=reports['native-third']
    assert core['passed'] and core['ownedPtimer'] and core['restoreCore'] and core['releaseRuntime']
    own=ROOT/'engine/cpu/tcg/ptimer_owned.c'
    for name in ('final-baseline','final-trace','native-third'):
        assert reports[name]['sourceBindings'][str(own)]==sha(own)
    assert {r['clock'] for r in core['runs']}=={'legacy','rational'}
    for r in core['runs']:
        assert r['passed'] and 'guest=16 mmio=4 irq=1 reset=1' in r['output']
    assert not any(core['replacedPtimer'] in str(arg) for arg in core['linkCommand'])
    result=dict(passed=True,cases=576,traceScenarios=144,identicalTraceLines=4311,
        controlsDetected=['rounding','fraction','transaction'],
        reports={n:d['reportSha256'] for n,d in reports.items()},
        implementationSha256=sha(own),analyzerSha256=sha(Path(__file__)),
        scope='Private MCU timer, upstream mock contract and observable transaction traces; real Core v3 replay/IRQ/DWT and terminal retirement in two clock modes. Not full timer input-domain equivalence, production replacement, performance acceptance or license clearance.')
    output=RESULTS/(PREFIX+'campaign.json')
    output.write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: 576 cases, 144 exact traces, three controls, real Core in two clocks')

if __name__=='__main__':
    main()
