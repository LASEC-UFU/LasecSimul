"""Check the bound native-ptimer campaign and freeze its exact sources.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import io
import json
from pathlib import Path
import re
import zipfile


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prefix',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    assert not args.output.exists(), 'never overwrite campaign evidence'
    archive_path=Path(str(args.prefix)+'-source.zip')
    assert not archive_path.exists(), 'never overwrite source evidence'
    controls=('skip-fields','early-mutate','skip-phase','skip-notify')
    reports={}
    for case in ('normal',*controls):
        suffix='-final' if case=='normal' else '-final-'+case
        path=Path(str(args.prefix)+suffix+'.json')
        data=json.loads(path.read_text(encoding='utf8'))
        assert data['control']==('normal' if case=='normal' else case)
        assert data['originalObjectReplaced'] and data['acceptedBaseUnchanged']
        assert [r['clock'] for r in data['runs']]==['legacy','rational']
        for run in data['runs']:
            assert not run['timedOut']
            if case=='normal':
                assert data['passed'] and run['passed'] and run['returncode']==0 and run['checks']==626
                rows=re.findall(r'snapshot scenario=(\d) phase=375 shift=20375 ties=ABTC callbacks=(\d) expiry=(\d+)',run['stdout'])
                assert rows==[('0','3','90875'),('1','2','90875'),('2','3','90875'),('3','3','2353875')]
            else:
                assert not data['passed'] and not run['passed'] and run['returncode']!=0
                assert data['expectedFaultDetected'] and run['expectedFaultDetected']
                assert data['expectedFault'] in run['stderr']
        reports[case]=(path,data)
    normal=reports['normal'][1]
    for _,data in reports.values():
        for key in ('inputs','baseIdentity','runtimeObjectsSha256','originalObject','originalObjectSha256'):
            assert data[key]==normal[key], key
    history={};frozen={}
    with zipfile.ZipFile(archive_path,'w',zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(args.prefix.parent.glob(args.prefix.name+'-*.json')):
            data=json.loads(path.read_text(encoding='utf8'))
            history[str(path)]=dict(sha256=sha(path.read_bytes()),passed=data['passed'])
            source=Path(data['sourceSnapshot']).read_bytes()
            assert sha(source)==data['sourceSnapshotSha256']
            expected=list((data['inputs']|data['generated']).items())
            with zipfile.ZipFile(io.BytesIO(source)) as snapshot:
                assert len(snapshot.namelist())==len(expected)
                for i,(name,digest) in enumerate(expected):
                    entry=str(i)+'/'+Path(name).name
                    content=snapshot.read(entry)
                    assert sha(content)==digest
                    target=path.stem+'/'+entry
                    archive.writestr(target,content);frozen[target]=digest
    # Independent picosecond oracle: 70 ns expiry, 500 ps origin, restore after
    # advancing from 10.875 ns to 31.250 ns. Native period truncation is retained.
    shift=31250-10875
    assert shift==20375 and 70000+500+shift==90875
    assert 2333000+500+shift==2353875
    result=dict(passed=True,inputs={str(p):sha(p.read_bytes()) for p,_ in reports.values()},
                checksPerClock=626,clocks=['legacy','rational'],detectedControls=4,
                preservedPhasePs=375,originShiftPs=shift,remainingTimePs=70500-10875,
                restoredExpiryPs=[90875,90875,90875,2353875],tieOrder='ABTC',
                history=history,archive=str(archive_path),archiveSha256=sha(archive_path.read_bytes()),
                frozenSources=frozen,analyzerSha256=sha(Path(__file__).read_bytes()),
                scope='Owned numeric native-ptimer capture/restore into the same Core event queue. Active, stopped, periodic, one-shot, SysTick policies and fractional period; 375 ps phase, future-only queue clock, fresh sequence and exact real callbacks. No CPU execution, aggregate CPU/controller/clock load, full queue ordering restore, public API, licensing or global speed acceptance.')
    args.output.write_text(json.dumps(result,indent=2)+'\n',encoding='utf8')
    print('Bound ptimer campaign passed: 626 checks per clock; four controls detected in both clocks.')


if __name__=='__main__':main()
