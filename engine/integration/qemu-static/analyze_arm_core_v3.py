"""Audit actual v3 Core-bound restore/replay/expiry and the preceding paths.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from fractions import Fraction
import hashlib
import json
from pathlib import Path
import re
import zipfile


def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prefix',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    archive=Path(str(args.prefix)+'-source.zip')
    assert not args.output.exists() and not archive.exists(), 'never overwrite evidence'
    controls=('core-skip-cpu','core-skip-timer','core-skip-dwt','core-early-notify',
              'core-early-cpu','core-ignore-frontier','core-allow-service')
    inputs={};counts={};frozen={};reports={}
    required=('sameEpoch=1 allLegs=1 notification=afterCommit nativeLoads=0',
              'shiftPs=62500 expiryPs=1437500 replayInstructions=1 ram=preserved raw=preserved',
              'rejected=10 sameEpoch=1 fractionalReplay=1 afterReset=1 timerFiredPs=2062500 dwt=139 nativeLoads=0')
    expected_counts={'first':{'legacy':10476,'rational':10470},
                     'native':{'legacy':10418,'rational':10416},
                     'cpu-only':{'legacy':10603,'rational':10603}}
    expected_mmio={'first':[250,312,875,937],'native':[250,312,937,1000],'cpu-only':[250,312,812,875]}
    normal=None
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as out:
        for case in ('first',*controls,'native','cpu-only'):
            path=Path(str(args.prefix)+'-'+case+'.json');data=json.loads(path.read_text())
            assert data['passed']
            assert [r['clock'] for r in data['runs']]==['legacy','rational']
            normal=normal or data
            for key in ('baseIdentity','baseObjectsSha256','inventorySha256'):
                assert data[key]==normal[key]
            for run in data['runs']:
                assert run['passed'] and not run['timedOut']
                if case in controls:
                    assert run['returncode']!=0 and run['expectedFault'] in run['output']
                    continue
                assert run['returncode']==0 and run['checks']==expected_counts[case][run['clock']]
                counts.setdefault(case,{})[run['clock']]=run['checks']
                measured=[int(n) for n in re.findall(r'ARM core MMIO: phase=\d+ write=\d+ cycle=\d+ ns=(\d+)',run['output'])]
                assert measured==expected_mmio[case]
                assert all(run[k] for k in ('cpuFreed','graphFreed','backingFreed','runtimeFreed','mappingsFreed'))
                assert run['coreRestored']==(case=='first')
                assert run['stateRestored']==(case=='native')
                assert run['cpuRestored']==(case=='cpu-only')
                guest=16 if case=='first' else 17 if case=='native' else 15
                assert f'guest={guest} mmio=4 irq=1 reset=1 retained=0' in run['output']
                if case=='first':
                    assert all(text in run['output'] for text in required)
                    assert 'RCU callbacks drained and thread joined; pending=0' in run['output']
            dist=Path(data['linkCommand'][-1]).parent
            for name,digest in data['sourceBindings'].items():
                if name in normal['sourceBindings']:assert digest==normal['sourceBindings'][name]
                source=dist/'source-snapshot'/Path(name).name
                assert sha(source)==digest
                target=path.stem+'/'+source.name;out.write(source,target);frozen[target]=digest
            inputs[str(path)]=sha(path);reports[case]=dict(passed=data['passed'],control=data['control'])
    period=Fraction(10**12,16000000)
    assert period==62500 and 1375000+period==1437500
    assert 1062500+(1375000-375000)==2062500
    assert [int((c*period+period)/1000) for c in (13,14)]==[875,937]
    result=dict(passed=True,inputs=inputs,checks=counts,detectedControls=7,clocks=['legacy','rational'],
                replayedInstructions=1,actualGuestInstructions=16,mmioNs=expected_mmio['first'],
                firstShiftPs=62500,firstRestoredExpiryPs=1437500,afterResetShiftPs=687500,
                actualTimerFirePs=2062500,dwtCount=139,rejectedPreservingState=10,
                archive=str(archive),archiveSha256=sha(archive),frozenSources=frozen,analyzerSha256=sha(Path(__file__)),
                scope='Experimental single-private-M4F v3 aggregate CPU/NVIC/SysTick/DWT/own-clock restore at synchronized completed frontiers. Real external IRQ instruction replay after +62.5 ns restore with Core binding alive, and actual Core SysTick callback/pending IRQ after reset and +687.5 ns restore at 2062.5 ns. Caller supplies persistent affine mapping, deferred notification, no native load, no global/queue/raw/RAM rewind. Whole-queue ticket history, multi-CPU scheduling, arbitrary services, board state, public backend/Core descriptor integration, licensing and global speed acceptance remain outside this acceptance.')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    print('v3 aggregate campaign verified: actual fractional replay/expiry, seven controls, native and CPU-only regressions.')


if __name__=='__main__':main()
