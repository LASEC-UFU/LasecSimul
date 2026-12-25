"""Publish only owned tools and structured source-provider evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import zipfile
from native_packet_sdk import save,sha


def main():
    assert __debug__
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--campaign',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    campaign=args.campaign.resolve()
    output=args.output.resolve()
    package=campaign/'source-package-offline'
    controls=campaign/'provider-controls'
    config=campaign/'configuration-restored'
    for path in (package/'capture-report.json',campaign/'restored-source-restoration.json',controls/'report.json',config/'report.json'):
        assert json.loads(path.read_text())['passed'],path
    capture=json.loads((package/'capture-report.json').read_text())
    restoration=json.loads((campaign/'restored-source-restoration.json').read_text())
    assert capture['sourceRecipeSha256']==restoration['sourceRecipeSha256']==sha(package/'source-recipe.json')
    entries={}
    def add(name,path):
        assert name not in entries
        entries[name]=path
    for name in ('source-recipe.json','source-recipe.sha256','capture-report.json'):
        add('source/'+name,package/name)
    add('source/restoration.json',campaign/'restored-source-restoration.json')
    add('controls/report.json',controls/'report.json')
    for path in controls.glob('*/result.log'):add('controls/'+path.parent.name+'/result.log',path)
    for name in ('report.json','commands.json','header-comparisons.json','compile-graph.json','source-inputs.json','source-materialization.json','launch.json'):
        add('configuration/'+name,config/name)
    for name in ('native_source_provider.py','probe_native_source_provider.py','collect_native_source_evidence.py'):
        add('owned-tools/'+name,Path(__file__).with_name(name))
    for name,digest in {**capture['inputs'],**json.loads((controls/'report.json').read_text())['inputs']}.items():
        assert sha(name)==digest,('campaign tool/input changed',name)
    output.mkdir(parents=True,exist_ok=False)
    archive=output/'evidencia-texto.zip'
    table=[]
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED) as bundle:
        for name,path in sorted(entries.items()):
            raw=path.read_bytes()
            raw.decode('utf-8')
            bundle.writestr(name,raw)
            table.append(dict(path=name,bytes=len(raw),sha256=sha(path)))
    save(output/'manifesto.json',dict(passed=True,archiveSha256=sha(archive),entries=table,
        thirdPartySourceBodiesPublished=False,patchBodiesPublished=False,sdkBodiesPublished=False,
        binariesPublished=False,pcTelemetryPublished=False,nativeProviderRebuilt=False,fullAuditComplete=False))
    with zipfile.ZipFile(archive) as bundle:
        assert set(bundle.namelist())==set(entries)
        for row in table:
            import hashlib
            assert hashlib.sha256(bundle.read(row['path'])).hexdigest()==row['sha256']
    print(json.dumps(dict(passed=True,entries=len(table),archiveSha256=sha(archive))))


if __name__=='__main__':main()
