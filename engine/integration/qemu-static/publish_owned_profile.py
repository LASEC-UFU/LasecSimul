"""Preserve sampled owner evidence and its scope/counter validation.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from test_service_api import sha


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();read=lambda f:json.loads(Path(f).read_text())
    paths={name:root/folder/'report.json' for name,folder in dict(client67='client-67-v3',client61='client-61-v1',profile='profile-v2').items()}
    reports={name:read(file) for name,file in paths.items()}
    for name,report in reports.items():
        assert report['passed']
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
        for row in report.get('commands',[]):
            assert not row['returncode'];log=Path(row['log']);log=log if log.is_absolute() else paths[name].parent/log
            for key in ('sha256','logSha256'):
                if key in row:assert sha(log)==row[key],log
    profile=reports['profile'];assert profile['functionalProcesses']==6 and not profile['throughputEvidence']
    assert profile['completeCpuRamClockAndMmioCompared'] and profile['inclusiveNestedPhases']
    for row in profile['results']:
        phases=row['profile']['phases'];assert len(phases)==19 and phases['modelWrite']['calls']==20006
        assert phases['nativeIrq']['calls']+phases['ownedIrq']['calls']==39998
    evidence=dict(passed=True,diagnosticOnly=True,throughputEvidence=False,productionPromotion=False,fullAuditComplete=False,
        functionalProcesses=6,fullStateComparisonProcesses=2,untracedDiagnosticProcesses=4,strides=[67,61],phases=19,
        nativeProviderUnchanged=True,productCoreUnchanged=True,inclusiveNestedPhases=True,emptyHelperThreadRecordsVerified=True,
        summaryNs=profile['summaryNs'])
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def add(z,name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        for name,file in paths.items():
            add(z,name+'/report.json',file)
            for row in reports[name].get('commands',[]):
                log=Path(row['log']);log=log if log.is_absolute() else file.parent/log;add(z,name+'/logs/'+log.name,log)
            for file in reports[name].get('artifacts',{}):
                path=Path(file)
                if path.suffix in ('.cpp','.h','.hpp','.json','.S'):add(z,name+'/artifacts/'+path.name,path)
        for name in ('owned_domain_profile.hpp','build_owned_profile.py','test_owned_profile.py','publish_owned_profile.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for folder in ('client-67-v1','client-67-v2','profile-v1'):
            for file in (root/folder).iterdir():
                if file.suffix in ('.json','.log','.cpp'):add(z,'earlier/'+folder+'/'+file.name,file)
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
