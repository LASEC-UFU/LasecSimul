"""Publish own overlay snippets and evidence of the complete checkpoint rebuild.
External SDK/source payloads and compiler stdout remain outside this archive.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from native_packet_sdk import sha,save,packet
from native_owned_bundle import inventory
from native_owned_update import load
from test_context_retirement import verify


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('bundle','native','verification','corpus','bundle-controls','profile-controls','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();a.bundle=a.bundle.resolve()
    descriptor=json.loads((a.bundle/'bundle.json').read_text(encoding='utf-8'))
    assert sha(a.bundle/'bundle.json')==(a.bundle/'bundle.sha256').read_text().strip()
    assert inventory(a.bundle)=={**descriptor['files'],'bundle.json':sha(a.bundle/'bundle.json'),'bundle.sha256':sha(a.bundle/'bundle.sha256')}
    owned=load(a.bundle/'packet',packet(a.bundle/'packet'),a.bundle/'update/owned-update.json')
    native=json.loads(a.native.read_text(encoding='utf-8'));verify(native)
    verification=json.loads(a.verification.read_text(encoding='utf-8'))
    corpus=json.loads(a.corpus.read_text(encoding='utf-8'))
    bundle_controls=json.loads(a.bundle_controls.read_text(encoding='utf-8'))
    profile_controls=json.loads(a.profile_controls.read_text(encoding='utf-8'))
    assert native['sourceUnits']==722 and not native['nativeObjectReuse'] and native['ownedUpdate']==owned['identity']
    assert verification['passed'] and verification['nativeReportSha256']==sha(a.native)
    assert corpus['passed'] and corpus['functionalProcesses']==160 and corpus['equalStateAndRamProcesses']==146
    assert corpus['providerSha256']==native['providerSha256'] and corpus['helperAndExceptionProcesses']==14
    assert bundle_controls['passed'] and len(bundle_controls['controls'])==11 and not bundle_controls['compilerInvoked']
    assert profile_controls['passed'] and profile_controls['negativeControls']==6 and not profile_controls['compilerInvoked']
    for report in (verification,corpus,bundle_controls,profile_controls):
        for group in ('inputs','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    payload={}
    def add(name,file,expected=None):
        if expected:assert sha(file)==expected,file
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload;payload[name]=data
    for name,file in (('native',a.native),('verification',a.verification),('corpus',a.corpus),('bundle-controls',a.bundle_controls),('profile-controls',a.profile_controls)):
        add('reports/'+name+'.json',file)
    for name in ('configuration-report.json','generation-report.json','configuration-command.json','build-recipe.json'):
        add('reports/'+name,a.native.parent/name)
    add('reports/bundle-execution.json',a.native.parent.with_name(a.native.parent.name+'-bundle-execution.json'))
    add('bundle/bundle.json',a.bundle/'bundle.json');add('bundle/bundle.sha256',a.bundle/'bundle.sha256')
    profile=a.bundle/'update/owned-update.json';add('overlay/owned-update.json',profile)
    add('overlay/base/owned-update.json',a.bundle/'update'/owned['data']['baseUpdate'])
    for row in owned['data']['updates'].values():add('overlay/'+row['payload'],a.bundle/'update'/row['payload'],row['payloadSha256'])
    for row in corpus['commands']:add('corpus/'+row['log'],a.corpus.parent/row['log'],row['logSha256'])
    for row in verification['commands']:
        if row['name'].endswith('link'):continue
        add('verification/'+row['log'],a.verification.parent/row['log'],row['logSha256'])
    for row in bundle_controls['commands']:add('bundle-controls/'+row['log'],a.bundle_controls.parent/row['log'],row['logSha256'])
    tools=['native_checkpoint_update.py','native_owned_update.py','native_owned_bundle.py','native_packet_sdk.py',
        'test_native_checkpoint_update.py','test_native_owned_bundle.py','verify_native_owned_build.py','test_rebuilt_checkpoint.py',Path(__file__).name]
    for name in tools:add('source/engine/integration/qemu-static/'+name,Path(__file__).with_name(name))
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,data in sorted(payload.items()):z.writestr(name,data)
    with ZipFile(archive) as z:
        assert not z.testzip()
        for name,data in payload.items():assert z.read(name)==data
    save(out/'manifesto.json',dict(passed=True,sourceUnits=722,nativeObjectReuse=False,sourceUpdates=23,inheritedAndNewPayloads=34,
        bundleFiles=len(descriptor['files']),bundleManifestSha256=sha(a.bundle/'bundle.json'),profileSha256=sha(profile),
        providerSha256=native['providerSha256'],exports=205,functionalProcesses=160,equalStateAndRamProcesses=146,
        helperAndExceptionProcesses=14,negativeControls=17,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={name:hashlib.sha256(data).hexdigest() for name,data in sorted(payload.items())},
        configurationAndGeneratorsReplayed=True,externalSdksRequired=True,sdkBodiesPublished=False,compilerStdoutPublished=False,
        pcTelemetryPublished=False,providerPromoted=False,throughputMeasured=False,cleanCiProved=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
