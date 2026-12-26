"""Reject changed architectural data and ratios after evidence hashes renew.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from native_packet_sdk import sha,save
from verify_snapshot_view_evidence import verify


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('evidence','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();assert verify(args.evidence)['passed']
    original=json.loads((args.evidence/'manifesto.json').read_text())
    with ZipFile(args.evidence/original['archive']) as bundle:source={name:bundle.read(name) for name in bundle.namelist()}
    args.output.mkdir(parents=True,exist_ok=False);results=[]
    for name in ('changed-register','changed-ratio'):
        manifest=json.loads(json.dumps(original));payload=dict(source)
        group='fuzz-functional' if name=='changed-register' else 'rebuilt-measure'
        entry=manifest['reports'][group];report=json.loads(payload[entry])
        if name=='changed-register':
            case=next(case for case in report['cases'] if case['kind']=='loop')
            command=next(row for row in report['commands'] if row['name']==case['name'])
            file=command['command'][-2];data_entry=manifest['files'][file]['entry']
            state=json.loads(payload[data_entry]);state['regs'][0]^=1
            payload[data_entry]=(json.dumps(state,indent=2)+'\n').encode()
            digest=hashlib.sha256(payload[data_entry]).hexdigest()
            for value in manifest['files'].values():
                if value['entry']==data_entry:value['sha256']=digest
            report['artifacts'][file]=digest
        else:
            report['summary'][0]['medianSpeedup']+=0.125
        payload[entry]=(json.dumps(report,indent=2)+'\n').encode()
        directory=args.output/name;directory.mkdir();archive=directory/manifest['archive']
        with ZipFile(archive,'x',ZIP_DEFLATED) as bundle:
            for key,data in sorted(payload.items()):bundle.writestr(key,data)
        manifest['entrySha256']={key:hashlib.sha256(data).hexdigest() for key,data in payload.items()}
        manifest['archiveSha256']=sha(archive);save(directory/'manifesto.json',manifest)
        rejected=False
        try:verify(directory)
        except AssertionError:rejected=True
        assert rejected,name;results.append(dict(name=name,rejected=True,hashesRenewed=True))
    save(args.output/'report.json',dict(passed=True,controls=results))
    print(json.dumps(dict(passed=True,rejectedControls=len(results))))


if __name__=='__main__':main()
