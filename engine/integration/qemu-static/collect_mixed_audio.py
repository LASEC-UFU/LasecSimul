"""Publish finite mixed-audio evidence without binaries or private PC logs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args()
    root=a.campaign.resolve()
    accepted=root/'smoke-stop-sealed'
    report=json.loads((accepted/'report.json').read_text())
    assert report['passed'] and report['audio'] and report['smoke'] and len(report['rows'])==1
    assert report['cycles']==1 and report['peers']==1 and report['fences']==0
    row=report['rows'][0]
    assert row['mode']=='service' and row['factor']==0 and row['passed']
    assert [t['rows'] for t in row['audioTraces']]==[38641,8051,8051]
    assert all(t['first']==0 and t['last']==805000000 for t in row['audioTraces'])
    for group in ('inputs','artifacts'):
        for name,digest in report[group].items():
            assert sha(name)==digest,name
    commands=json.loads((accepted/'commands.json').read_text())
    assert all(c['returncode']==c['expected'] for c in commands)
    assert len(report['negatives'])==1 and report['negatives'][0]['detected']
    text=(accepted/'service-0.log').read_text()
    match=re.search(r'MIXED_AUDIO_DONE rate=48000 rows=38641 holds=(\d+) fastSlowEqual=1 pause=1 stopSealed=1 finalBytes=1',text)
    assert match and int(match[1])>=4
    payload={}
    for directory in root.iterdir():
        if not directory.is_dir():continue
        attempt_inputs=json.loads((directory/'inputs.json').read_text())
        named={Path(n).name:h for n,h in attempt_inputs.items()}
        for path in directory.iterdir():
            if path.is_file() and path.suffix in ('.json','.log','.txt','.S'):
                payload[directory.name+'/'+path.name]=path.read_bytes()
        for subdirectory in ('own-sources','own-source-attempt','project'):
            source=directory/subdirectory
            if source.is_dir():
                for path in source.iterdir():
                    assert path.is_file()
                    assert path.suffix in ('.cpp','.hpp','.py','.txt')
                    if path.name in named:assert sha(path)==named[path.name],path
                    payload[directory.name+'/'+subdirectory+'/'+path.name]=path.read_bytes()
    script=Path(__file__).resolve()
    payload['tools/'+script.name]=script.read_bytes()
    out=a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    transcoded=[]
    archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,raw in sorted(payload.items()):
            original=hashlib.sha256(raw).hexdigest()
            try:raw.decode('utf-8')
            except UnicodeDecodeError:
                assert name.endswith('.log'),name
                raw=raw.decode('cp1252').encode('utf-8')
                transcoded.append(dict(name=name,encoding='cp1252',originalSha256=original))
            assert b'\0' not in raw,name
            payload[name]=raw
            z.writestr(name,raw)
    save(out/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),entries=len(payload),
        entrySha256={n:hashlib.sha256(raw).hexdigest() for n,raw in payload.items()},transcodedLogs=transcoded,
        acceptedPhase=accepted.name,scenario='service-one-F411-GHDL-PLC-Livre-native-audio-scope-logic',
        audioRows=38641,scopeRows=8051,logicRows=8051,audioRateHz=48000,retentionHolds=int(match[1]),
        processWallSeconds=row['processWallSeconds'],virtualEndNs=805000001,
        completeSpeedMatrix=False,browserConsumerTested=False,audioPlaybackTested=False,
        throughputAccepted=False,fullAuditComplete=False,privatePcLogsIncluded=False,
        thirdPartyBodiesIncluded=False,binariesIncluded=False))
    print(json.dumps(dict(passed=True,entries=len(payload),output=str(out))))


if __name__=='__main__':main()
