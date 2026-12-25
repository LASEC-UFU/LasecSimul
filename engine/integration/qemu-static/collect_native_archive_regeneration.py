"""Collect text evidence of automatic ARM profile source-epoch regeneration.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from zipfile import ZipFile,ZipInfo,ZIP_DEFLATED
from native_packet_sdk import packet,sha,save
from native_archive_profile import pe_image


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('root','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.root.resolve();out=a.output.resolve();assert not out.exists()
    report=json.loads((root/'report.json').read_text(encoding='utf-8'));assert report['passed']
    assert report['recipeByteIdentical'] and report['sourceAndReplayBytesIdentical'] and report['negativeControls']==5
    assert report['automaticSnapshots']==3 and not report['nativeCompilationRepeated'] and not report['freshNativeBuildRepeated']
    for file,digest in report['inputs'].items():assert sha(file)==digest,file
    proof_dir=root/'automatic proof';proof=json.loads((proof_dir/'report.json').read_text(encoding='utf-8'))
    assert proof['passed'] and proof['usedForDiagnosisOnly'] and proof['nativeObjectReuse'] and proof['negativeControlLinkRefused']
    for group in ('inputs','protected','artifacts'):
        for file,digest in proof[group].items():assert sha(file)==digest,file
    parent=json.loads(Path(proof['referenceNative']).read_text(encoding='utf-8'))
    assert sha(proof['provider'])==proof['providerSha256'] and sha(parent['provider'])==parent['providerSha256']
    assert pe_image(proof['provider'])[0]==pe_image(parent['provider'])[0]
    recipe=packet(root/'regenerated packet');assert recipe['version']==3 and len(recipe['units'])==722
    assert sha(root/'regenerated packet/recipe.json')==report['acceptedRecipeSha256']==report['regeneratedRecipeSha256']
    assert len(report['cases'])==7 and len(report['commands'])==7 and all(row['passed'] for row in report['cases'])
    assert all(row['outputAbsent'] for row in report['cases'] if row['name'] not in ('automatic-proof','regenerate'))
    payload={}
    def add(name,file):
        raw=Path(file).read_bytes();raw.decode('utf-8');assert b'\0' not in raw and name not in payload;payload[name]=raw
    for name in ('report.json','commands.json','cases.json'):add('campaign/'+name,root/name)
    for label,directory,rows in (('campaign',root,report['commands']),('proof',proof_dir,proof['commands'])):
        for row in rows:
            log=directory/row['log'];assert sha(log)==row['logSha256'];add(label+'/'+row['log'],log)
    for name in ('report.json','commands.json','image-comparison.json','source-aliases.json','provider.map'):add('proof/'+name,proof_dir/name)
    for file in (proof_dir/'executed-source').iterdir():assert file.suffix=='.py';add('proof/executed-source/'+file.name,file)
    for name in ('recipe.json','recipe.sha256','archive-profile-change.json','profile-parent-recipe.json','profile-parent-map.txt','replay.py'):
        add('packet/'+name,root/'regenerated packet'/name)
    own=('test_native_archive_regeneration.py','collect_native_archive_regeneration.py','native_archive_profile.py',
         'prepare_native_archive_profile.py','native_packet_sdk.py','test_context_retirement.py')
    for name in own:add('source/engine/integration/qemu-static/'+name,Path(__file__).with_name(name))
    out.mkdir(parents=True);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'w',compression=ZIP_DEFLATED,compresslevel=9) as zip:
        for name,raw in sorted(payload.items()):
            info=ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=ZIP_DEFLATED;zip.writestr(info,raw)
    with ZipFile(archive) as zip:assert zip.testzip() is None and all(zip.read(n)==raw for n,raw in payload.items())
    import hashlib
    save(out/'manifesto.json',dict(passed=True,entries=len(payload),archive=archive.name,archiveSha256=sha(archive),
        entrySha256={n:hashlib.sha256(raw).hexdigest() for n,raw in sorted(payload.items())},automaticSnapshots=3,negativeControls=5,
        regeneratedRecipeSha256=report['regeneratedRecipeSha256'],recipeByteIdentical=True,sourceAndReplayBytesIdentical=True,
        acceptedProviderSha256=report['acceptedProviderSha256'],diagnosticObjectReuse=True,nativeCompilationRepeated=False,
        freshNativeBuildRepeated=False,sourceAndSdkBodiesIncluded=False,binariesIncluded=False,privatePcLogsIncluded=False,
        configurationGeneratorsReplayed=False,fullR02Complete=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
