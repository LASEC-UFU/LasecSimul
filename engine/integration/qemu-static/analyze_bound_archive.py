"""Verify owned bound SysTick archives, DWT clock routing and native regression.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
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
    controls=('bound-wire-reserved','bound-ignore-dwt','bound-allow-native','bound-ignore-phase')
    records={};inputs={};counts={};frozen={}
    marker='ARM core bound snapshot: version=3 expiryPs=1375000 fractionalPlanPs=1437500 dwt=123,125,123 aggregate=refused nativeLoads=0'
    normal=None
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as out:
        for case in ('first',*controls):
            path=Path(str(args.prefix)+'-'+case+'.json');data=json.loads(path.read_text())
            assert data['passed'] and data['snapshotBound']
            assert [r['clock'] for r in data['runs']]==['legacy','rational']
            normal=normal or data
            for key in ('baseIdentity','baseObjectsSha256','inventorySha256'):
                assert data[key]==normal[key]
            for run in data['runs']:
                assert run['passed'] and not run['timedOut']
                if case=='first':
                    assert run['returncode']==0 and run['checks']==10571 and marker in run['output']
                    assert all(run[k] for k in ('boundSnapshot','stateRestored','cpuFreed','graphFreed','backingFreed','runtimeFreed'))
                    assert 'guest=17 mmio=4 irq=1 reset=1 retained=0' in run['output']
                    assert re.findall(r'ARM core MMIO: phase=\d+ write=\d+ cycle=\d+ ns=(\d+)',run['output'])==['250','312','937','1000']
                    counts[run['clock']]=run['checks']
                else:
                    assert run['returncode']!=0 and run['expectedFault'] in run['output']
            dist=Path(data['linkCommand'][-1]).parent
            for name,digest in data['sourceBindings'].items():
                if name in normal['sourceBindings']:assert digest==normal['sourceBindings'][name]
                source=dist/'source-snapshot'/Path(name).name
                assert sha(source)==digest
                target=path.stem+'/'+source.name;out.write(source,target);frozen[target]=digest
            inputs[str(path)]=sha(path);records[case]=data
        here=Path(__file__).resolve().parent
        old_builder=here/'test_tcg_prepared_run.py'
        old_fixture=here/'tcg-arm-snapshot-save-test.c'
        legacy_counts={}
        for clock in ('legacy','rational'):
            path=Path(str(args.prefix)+'-legacy-builder-'+clock+'.json');data=json.loads(path.read_text())
            assert data['passed'] and data['returncode']==0 and data['checks']==149812
            assert data['clock']==clock and data['probe']=='snapshot'
            assert data['builderSha256']==sha(old_builder) and data['fixtureSha256']==sha(old_fixture)
            assert len(data['snapshotTimerClockReplacements'])==2
            for name,digest in data['snapshotSupportSha256'].items():assert sha(Path(name))==digest
            legacy_counts[clock]=data['checks'];inputs[str(path)]=sha(path)
        # Preserve the legacy fixture and its local included helpers/oracles too.
        extra={old_builder,old_fixture,*here.glob('tcg-snapshot-*.inc'),*here.glob('snapshot_*_oracle.py')}
        pending=list(extra)
        while pending:
            source=pending.pop()
            for name in re.findall(r'#include "([^"]+)"',source.read_text(encoding='utf8')):
                child=here/name
                if child.is_file() and child not in extra:extra.add(child);pending.append(child)
        for source in sorted(extra):
            target='legacy-support/'+source.name;out.write(source,target);frozen[target]=sha(source)
    assert 1375000+(437500-375000)==1437500
    result=dict(passed=True,inputs=inputs,privateCpuChecks=counts,nativeSnapshotChecks=legacy_counts,
                detectedControls=4,formatVersions=dict(native=2,bound=3,boundSysTickSection=1,ptimerWireBytes=112),
                savedExpiryPs=1375000,fractionalPlannedExpiryPs=1437500,dwtObserved=[123,125,123],
                archive=str(archive),archiveSha256=sha(archive),frozenSources=frozen,analyzerSha256=sha(Path(__file__)),
                scope='Private M4F Core-bound numeric SysTick archive/save, bounded CPU/controller decoding and fractional deadline planning. Native DWT uses the binding logical clock. Controlled queue-domain advance/rebase tests that bridge, without synchronizing or executing CPU in that controlled interval. Native v2 aggregate restore then replays real instructions and completes full retirement. v3 aggregate application is refused, with no native load. Not complete Core-bound CPU restore, public backend, full queue restore, licensing or global speed acceptance.')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    print('Bound archive verified: 10571 private-core checks and 149812 native snapshot checks per clock; four controls.')


if __name__=='__main__':main()
