"""Collect structured proof of compilation from reconstructed source inputs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from native_packet_sdk import sha,save


def main():
    assert __debug__
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args()
    root=a.campaign.resolve()
    output=a.output.resolve()
    packet=root/'hydrated packet with spaces'
    native=root/'native source build'
    verification=root/'verification'
    paths={
        'source/seed.json':root/'source-free-seed/source-seed.json',
        'source/hydration.json':packet/'source-hydration.json',
        'source/restoration.json':root/'package-restored-source-restoration.json',
        'controls/report.json':root/'controls/report.json',
        'native/report.json':native/'report.json',
        'native/generation.json':native/'generation-report.json',
        'native/configuration.json':native/'configuration-report.json',
        'verification/report.json':verification/'report.json',
        'corpus/report.json':verification/'corpus/report.json',
        'corpus/metadata.json':verification/'corpus/metadata.json',
        'corpus/counter-witness.json':verification/'corpus/counter-witness.json'}
    reports={name:json.loads(path.read_text()) for name,path in paths.items()}
    assert all(report['passed'] for report in reports.values())
    recipe_sha=sha(packet/'recipe.json')
    assert reports['source/hydration.json']['nativeRecipeSha256']==recipe_sha
    assert reports['native/report.json']['recipeSha256']==recipe_sha
    assert reports['verification/report.json']['recipeSha256']==recipe_sha
    assert reports['native/report.json']['sourceUnits']==722
    assert not reports['native/report.json']['nativeObjectReuse']
    assert reports['verification/report.json']['corpusProcesses']==147
    assert len(reports['controls/report.json']['cases'])==9
    assert reports['source/hydration.json']['reconstructedCompilationTemplates']==1515
    for name in ('report.json','compile-graph.json','header-comparisons.json','source-materialization.json','commands.json','launch.json'):
        paths['configuration/'+name]=root/'configuration-build'/name
    for path in (root/'controls').glob('*/result.log'):
        paths['controls/'+path.parent.name+'/result.log']=path
    for name in ('native_source_packet.py','native_source_provider.py','probe_native_source_packet.py',
        'collect_native_source_build.py','verify_generated_native_build.py'):
        paths['owned-tools/'+name]=Path(__file__).with_name(name)
    assert sha(paths['owned-tools/native_source_packet.py'])==reports['source/seed.json']['sourceProviderToolSha256']
    for name,digest in reports['controls/report.json']['inputs'].items():assert sha(name)==digest,name
    output.mkdir(parents=True,exist_ok=False)
    archive=output/'evidencia-texto.zip'
    table=[]
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED) as z:
        for name,path in sorted(paths.items()):
            raw=path.read_bytes()
            raw.decode('utf-8')
            assert b'\0' not in raw
            z.writestr(name,raw)
            table.append(dict(path=name,sha256=sha(path),bytes=len(raw)))
    with zipfile.ZipFile(archive) as z:
        assert set(z.namelist())==set(paths)
        for row in table:assert hashlib.sha256(z.read(row['path'])).hexdigest()==row['sha256']
    save(output/'manifesto.json',dict(passed=True,archiveSha256=sha(archive),entries=table,
        sourceBodiesPublished=False,patchBodiesPublished=False,sdkBodiesPublished=False,
        binariesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(table),archiveSha256=sha(archive))))


if __name__=='__main__':main()
