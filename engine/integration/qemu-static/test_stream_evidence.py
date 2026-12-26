"""Reject incorrect state/RAM even when archive fingerprints are refreshed.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path,PureWindowsPath
from zipfile import ZipFile,ZIP_DEFLATED
from verify_stream_evidence import verify


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--manifest',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();manifest=a.manifest.resolve();original=json.loads(manifest.read_text())
    digest=lambda data:hashlib.sha256(data).hexdigest()
    archive=manifest.parent/original['archive'];before={str(f):digest(f.read_bytes()) for f in (manifest,archive)}
    positive=verify(manifest);out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    with ZipFile(archive) as z:accepted={name:z.read(name) for name in z.namelist()}
    controls=[]
    for kind,marker in (('register','loop state/RAM'),('ram','checkpoint RAM')):
        data=dict(accepted);meta=copy.deepcopy(original);report=json.loads(data['reports/functional.json'])
        commands={r['name']:r for r in report['commands']}
        if kind=='register':
            case=next(c for c in report['cases'] if c['variant']=='fast' and c['kind']=='loop')
            row=commands[case['name']];name='functional/states/'+PureWindowsPath(row['command'][-2]).name
            state=json.loads(data[name]);state['startRegs'][0]^=1
            data[name]=(json.dumps(state)+'\n').encode('utf-8')
        else:
            case=next(c for c in report['cases'] if c['variant']=='fast' and c['kind']=='checkpoint' and
                      commands[c['name']]['command'][-1] in report['artifacts'])
            path=commands[case['name']]['command'][-1];old=report['artifacts'][path]
            raw=bytearray.fromhex(data[meta['ramEvidence'][old]['entry']].decode('ascii'));raw[-1]^=1
            new=digest(raw);name='ram/'+new+'.hex';assert name not in data
            data[name]=(raw.hex()+'\n').encode('ascii');meta['ramEvidence'][new]=dict(entry=name,bytes=len(raw))
            report['artifacts'][path]=new
            data['reports/functional.json']=(json.dumps(report)+'\n').encode('utf-8')
        folder=out/kind;folder.mkdir();target=folder/meta['archive']
        with ZipFile(target,'x',ZIP_DEFLATED) as z:
            for name,body in sorted(data.items()):z.writestr(name,body)
        meta['entrySha256']={name:digest(body) for name,body in sorted(data.items())}
        meta['textEntries']=len(data);meta['archiveSha256']=digest(target.read_bytes())
        altered=folder/'manifesto.json';altered.write_text(json.dumps(meta)+'\n',encoding='utf-8',newline='\n')
        refused=False
        try:verify(altered)
        except AssertionError as error:
            refused=marker in str(error);reason=str(error)
        assert refused,(kind,'did not reject at semantic comparison')
        controls.append(dict(name=kind,rejected=True,reason=reason,archiveFingerprintsRefreshed=True))
    for file,value in before.items():assert digest(Path(file).read_bytes())==value
    result=dict(passed=True,positive=positive,negativeControls=controls,acceptedEvidenceUnchanged=True,
        inputs={**before,str(Path(__file__).resolve()):digest(Path(__file__).read_bytes()),
                str(Path(__file__).with_name('verify_stream_evidence.py').resolve()):digest(Path(__file__).with_name('verify_stream_evidence.py').read_bytes())},
        requiresNativeDll=False,requiresOriginalTemporaryPaths=False)
    (out/'report.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8',newline='\n')
    print(json.dumps(dict(passed=True,negativeControls=2,acceptedEvidenceUnchanged=True)))


if __name__=='__main__':main()
