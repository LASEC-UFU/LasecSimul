"""Recheck published full-state comparisons using only the evidence archive.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path,PureWindowsPath
from zipfile import ZipFile
from run_checkpoint_cost import differences


def verify(manifest):
    manifest=Path(manifest);meta=json.loads(manifest.read_text(encoding='utf-8'))
    digest=lambda data:hashlib.sha256(data).hexdigest()
    archive=manifest.parent/meta['archive'];assert digest(archive.read_bytes())==meta['archiveSha256'],'archive hash'
    with ZipFile(archive) as z:
        assert z.testzip() is None
        assert len(z.namelist())==len(set(z.namelist()))==meta['textEntries']
        assert set(z.namelist())==set(meta['entrySha256'])
        data={name:z.read(name) for name in z.namelist()}
    for name,raw in data.items():
        assert digest(raw)==meta['entrySha256'][name],name
        raw.decode('utf-8');assert b'\0' not in raw
    load=lambda name:json.loads(data[name])
    reports={key:load('reports/'+key+'.json') for key in ('functional','reference_functional','performance','replay')}
    assert all(r['passed'] for r in reports.values())
    ram={}
    for expected,row in meta['ramEvidence'].items():
        raw=bytes.fromhex(data[row['entry']].decode('ascii'))
        assert digest(raw)==expected and len(raw)==row['bytes'],'RAM content hash'
        ram[expected]=raw
    def artifact(group,path,kind):
        name=group+'/'+kind+'/'+PureWindowsPath(path).name
        raw=data[name];assert digest(raw)==reports[group]['artifacts'][path],name
        return raw
    def memory(group,path):return ram[reports[group]['artifacts'][path]]
    command={group:{r['name']:r for r in report['commands']} for group,report in reports.items()}
    def compare(left_group,right_group,name,kind):
        left=command[left_group][name];right=command[right_group][name]
        assert left['returncode']==right['returncode']==0,name
        a=artifact(left_group,left['log'],'logs').decode('utf-8')
        b=artifact(right_group,right['log'],'logs').decode('utf-8')
        assert 'RCU callbacks drained and thread joined; pending=0' in a and 'quarantined' not in a,name
        if kind=='checkpoint':
            parsed=False
            for prefix in ('coreCheckpointState=','prefixState='):
                values=lambda text:[json.loads(line[len(prefix):]) for line in text.splitlines() if line.startswith(prefix)]
                aa,bb=values(a),values(b);assert aa==bb,('checkpoint state',name)
                if aa:
                    assert memory(left_group,left['command'][-1])==memory(right_group,right['command'][-1]),('checkpoint RAM',name)
                    parsed=True
            if not parsed:
                marker='Helper-memory barrier/rollback/RCU checks passed' if 'stack-' in name or 'vector-host' in name else 'Exception-transition prefix refused without host effects'
                assert marker in a and marker in b,name
        elif kind=='loop':
            aa=load(left_group+'/states/'+PureWindowsPath(left['command'][-2]).name)
            bb=load(right_group+'/states/'+PureWindowsPath(right['command'][-2]).name)
            assert not differences(aa,bb,memory(left_group,left['command'][-1]),memory(right_group,right['command'][-1])),('loop state/RAM',name)
        else:
            assert kind=='save-load',kind
            values=lambda text:[json.loads(line) for line in text.splitlines() if line.startswith('{')]
            assert values(a)==values(b) and len(values(a))==1,('save/load state',name)
    functional=reports['functional'];assert functional['functionalProcesses']==470 and len(functional['cases'])==470
    for row in functional['cases']:compare('functional','reference_functional',row['name'],row['kind'])
    replay=reports['replay'];assert replay['functionalProcesses']==232 and len(replay['cases'])==232
    for row in replay['cases']:compare('replay','functional',row['name'],row['kind'])
    references={}
    for name in data:
        if name.startswith('reference/') and name.endswith('.json'):
            row=load(name);state=row['state'];references[(state['clock']['frequencyHz'],state['units'])]=row
    performance=reports['performance'];assert len(performance['windows'])==324
    for row in performance['windows']:
        actual=load('performance/states/'+PureWindowsPath(row['state']).name)
        expected=references[(168000000,row['units'])]
        assert not differences(expected['state'],actual,bytes.fromhex(expected['ramSnapshotsHex']),memory('performance',row['ram'])),('performance state/RAM',row['name'])
        assert row['wallNs']==actual['wallNs'] and row['profiled']==actual['profiled'],row['name']
    assert sum(not w['profiled'] for w in performance['windows'])==300
    for row in performance['triples']:
        assert row['captureSpeedup']==row['reference']['wallNs']/row['candidate']['wallNs']
        assert row['speedupAgainstUnit']==row['unit']['wallNs']/row['candidate']['wallNs']
    return dict(passed=True,functionalComparisons=470,rebuiltComparisons=232,performanceWindows=324,
        uniqueRamImages=len(ram),requiresNativeDll=False,requiresOriginalTemporaryPaths=False)


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--manifest',type=Path,required=True)
    print(json.dumps(verify(p.parse_args().manifest)))


if __name__=='__main__':main()
