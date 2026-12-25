# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish only own source and textual evidence for per-instance I/O admission."""
import argparse
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from build_io_admission import FILES
from pin_io_admission_exports import exports
from test_context_retirement import verify
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--campaign',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();directory=a.campaign.resolve();payload={};bindings=[]
    def add(name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload,name
        payload[name]=data
    native_path=directory/'native-v6/native-report.json';native=json.loads(native_path.read_text());verify(native)
    assert native['exportOrdinalsPreserved'] and not native['defaultAdmissionEnabled'] and not native['fullNativeRebuild']
    assert sha(native['legacyDefinitionProvider'])==native['legacyDefinitionProviderSha256']
    core_path=directory/'core-v1/report.json';core=json.loads(core_path.read_text())
    report_names=['native-v6/report.json','core-v1/report.json','public-accepted/report.json','core-tests-v2/report.json','corpus/report.json','editor/report.json','performance/report.json']
    reports={}
    for name in report_names:
        path=directory/name;report=json.loads(path.read_text());assert report['passed'] and not report['fullAuditComplete'],name
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():
                current=Path(file)
                if sha(current)!=digest:
                    assert name=='core-v1/report.json' and current.resolve()==ROOT/'engine/tests/core_io_admission.cpp',file
                    snapshot=directory/'core-v1/core_io_admission.cpp';assert sha(snapshot)==digest
                    bindings.append(dict(recordedPath=file,snapshot=str(snapshot),sha256=digest))
                else:assert sha(current)==digest,file
        add('reports/'+name,path);reports[name]=report
        for row in report.get('commands',[]):
            log=path.parent/row['log'];assert sha(log)==row['logSha256'],log
            if row['name'].startswith(('compile','link','dependencies','reference-exports','rebuilt-exports','legacy-exports')):continue
            add('logs/'+path.parent.name+'/'+log.name,log)
    assert reports['public-accepted/report.json']['processes']==96
    assert reports['core-tests-v2/report.json']['normalProcesses']==11 and reports['core-tests-v2/report.json']['badAbiProcesses']==12
    assert len(reports['corpus/report.json']['runs'])==147
    assert reports['editor/report.json']['editorEpochs']==28
    add('reports/native-v6/native-report.json',native_path)
    for name in ('recipe.json','closure.json','commands.json','checked-arm.def'):
        add('reports/native-v6/'+name,directory/'native-v6'/name)
    old=exports((directory/'native-v6/reference-exports.log').read_bytes())
    new=exports((directory/'native-v6/rebuilt-exports.log').read_bytes())
    legacy=exports((directory/'native-v6/legacy-exports.log').read_bytes())
    assert len(old)==203 and len(new)==204 and old==legacy==[row for row in new if row[2]!='lq_cpu_io_admission_api']
    payload['reports/export-ordinals.json']=(json.dumps(dict(reference=old,optional=new,legacy=legacy),indent=2)+'\n').encode()
    paths=list(FILES)+['core/src/mcu/lqemu/'+name for name in ('CheckedCpuSession.cpp','CheckedCpuSession.hpp','CheckedCpuService.cpp','CheckedCpuService.hpp')]
    paths += ['engine/tests/'+name for name in ('cpu_io_admission.c','core_io_admission.cpp','io_admission_bad_abi.c')]
    paths += ['engine/integration/qemu-static/'+name for name in ('build_io_admission.py','pin_io_admission_exports.py','build_core_io_admission.py','test_io_admission.py','test_core_io_admission.py','test_io_admission_editor.py','test_io_admission_performance.py','publish_io_admission.py')]
    for name in paths:add('source/'+name,ROOT/name)
    for name in FILES:assert (ROOT/name).read_bytes()==(directory/'native-v6/overlay'/name).read_bytes(),name
    add('source-historical/core_io_admission.cpp',directory/'core-v1/core_io_admission.cpp')
    for rate in ('0','1','1.5','2','2.5','3','switch'):add('histories/'+rate+'.json',directory/'editor'/('history-'+rate+'.json'))
    output=a.output.resolve();output.mkdir(parents=True,exist_ok=False);archive=output/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as stream:
        for name,data in sorted(payload.items()):stream.writestr(name,data)
    save(output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={name:__import__('hashlib').sha256(data).hexdigest() for name,data in payload.items()},
        providerSha256=native['providerSha256'],legacyDefinitionProviderSha256=native['legacyDefinitionProviderSha256'],
        historicalSourceBindings=bindings,publicProcesses=96,coreProcesses=23,corpusProcesses=147,editorProcesses=8,editorEpochs=28,
        performance=reports['performance/report.json']['statistics'],defaultAdmissionEnabled=False,coreSchedulerIntegrated=False,
        oldExportOrdinalsPreserved=True,fullNativeRebuild=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
