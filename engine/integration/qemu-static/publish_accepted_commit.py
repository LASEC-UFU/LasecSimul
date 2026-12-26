"""Publish accepted-time promotion evidence as own text, not SDK bodies.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from test_service_api import ROOT,sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','main','editor','baseline-editor','ctest','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args()
    paths={name:getattr(a,name) for name in ('main','editor','baseline_editor','ctest')}
    paths['campaign']=a.campaign/'report.json'
    reports={key:json.loads(path.read_text(encoding='utf-8')) for key,path in paths.items()}
    assert all(r['passed'] for r in reports.values())
    r=reports['campaign'];editor=reports['editor'];previous=reports['baseline_editor']
    assert r['functionalProcesses']==82 and r['negativeControls']==3 and r['ingressRaces']==4000
    assert r['nativeCommitProcesses']==18 and not r['futureTimeAccepted']
    assert reports['main']['productionMain'] and editor['epochs']==previous['epochs']==32
    assert reports['ctest']['tests']==2 and reports['ctest']['mainArtifactsUnchanged']
    for key,report in reports.items():
        groups=('artifacts',) if key=='baseline_editor' else ('inputs','protected','closures','artifacts')
        for group in groups:
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    key=lambda row:(row['model'],row['rate'],row['compiler'],row['epoch'])
    old={key(row):row for row in previous['histories']};assert len(old)==32
    for row in editor['histories']:
        for field in ('digitalSha256','analogSha256','transitions','rows'):assert row[field]==old[key(row)][field],(key(row),field)
    payload={}
    def add(name,file,digest=None):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload
        if digest:assert hashlib.sha256(data).hexdigest()==digest,file
        payload[name]=data
    for key,file in paths.items():add('reports/'+key+'.json',file)
    for row in r['commands']:
        if '-compile-' in row['name'] or '-link-' in row['name']:continue
        file=row['log'];add('campaign/'+Path(file).parent.name+'/'+Path(file).name,file,r['artifacts'][file])
    for file in (a.campaign/'source').rglob('*'):
        if file.is_file():
            relative=file.relative_to(a.campaign/'source');canonical=str((ROOT/relative).resolve())
            digest=r['inputs'].get(canonical,r['closures'].get(canonical));assert digest,canonical
            add('source/'+relative.as_posix(),file,digest)
    for mutant in r['mutants']:
        file=(a.campaign/'gcc'/(mutant+'.cpp')).resolve()
        add('mutants/'+file.name,file,r['artifacts'][str(file)])
    cmake=ROOT/'core/CMakeLists.txt';add('source/core/CMakeLists.txt',cmake,reports['main']['inputs'][str(cmake)])
    add('source/engine/integration/qemu-static/'+Path(__file__).name,__file__)
    for file,digest in editor['artifacts'].items():
        assert Path(file).suffix in ('.json','.log');add('editor/'+Path(file).name,file,digest)
    log=next(row['log'] for row in reports['ctest']['commands'] if row['name']=='ctest')
    add('ctest/ctest.log',log,reports['ctest']['artifacts'][log])
    runner=a.ctest.parent.parent/'run-ctest.py'
    add('ctest/run-ctest.py',runner,reports['ctest']['inputs'][str(runner.resolve())])
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as target:
        for name,data in sorted(payload.items()):target.writestr(name,data)
    with ZipFile(archive) as check:
        assert not check.testzip()
        for name,data in payload.items():assert check.read(name)==data
    save(a.output/'manifesto.json',dict(passed=True,functionalProcesses=82,negativeControls=3,
        acceptedScenarios=280,ingressRaces=4000,nativeCommitProcesses=18,nativeAccessProcesses=30,
        productionMain=True,editorEpochs=32,editorProcesses=18,editorHistoriesEqualBaseline=True,ctestTests=2,
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={name:hashlib.sha256(data).hexdigest() for name,data in sorted(payload.items())},
        acceptedTimeCommitImplemented=True,futureTimeAccepted=False,continuousBatchReservationImplemented=False,
        throughputMeasured=False,maxConcurrentCompilers=2,sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))

if __name__=='__main__':main()
