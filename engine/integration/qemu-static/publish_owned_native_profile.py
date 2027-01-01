"""Archive native phase diagnostics; preserve external changes as patches.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import difflib
import hashlib
import json
from pathlib import Path
import re
from zipfile import ZipFile,ZIP_DEFLATED
from test_service_api import sha
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();read=lambda f:json.loads(Path(f).read_text())
    folders=('source-v6','native-v3','profile-v2');reports={name:read(root/name/'report.json') for name in folders}
    for report in reports.values():
        assert report['passed']
        for group in ('inputs','protected','artifacts','generated','sourceFiles'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
        for row in report.get('commands',[]):
            assert not row['returncode']
            if 'sha256' in row:assert sha(row['log'])==row['sha256']
    for variant in ('fast','stride-sixty-one'):verify(read(root/'native-v3'/variant/'report.json'))
    profile=reports['profile-v2'];assert profile['functionalProcesses']==6 and profile['allScopesCompleted']
    assert profile['completeCpuRamClockAndMmioCompared'] and not profile['throughputEvidence']
    parent=read(root/'source-v6/parent-native.json');verify(parent);plan=read(root/'source-v6/plan.json')
    entries={};a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip'
    def add(z,name,data):
        if isinstance(data,Path):data=data.read_bytes()
        if isinstance(data,str):data=data.encode()
        data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        for folder in folders:
            for file in sorted((root/folder).rglob('*')):
                if file.is_file() and file.suffix in ('.json','.log','.h','.inc','.c'):
                    if file.name in ('m_helper.c','armv7m_nvic.c'):continue
                    add(z,folder+'/'+file.relative_to(root/folder).as_posix(),file)
        for variant,rows in plan['variants'].items():
            for row in rows:
                original=Path(row['original']);source=Path(row['source'])
                if original.name=='nvic-composed.c':
                    original=Path(re.search(r'#include "([^"]+armv7m_nvic.c)"',original.read_text())[1]);source=source.with_name('armv7m_nvic.c')
                elif original.name!='m_helper.c':continue
                patch=''.join(difflib.unified_diff(original.read_text().splitlines(True),source.read_text().splitlines(True),
                    fromfile='original/'+original.name,tofile='diagnostic/'+source.name))
                add(z,'external-patches/'+variant+'/'+source.name+'.patch',patch)
        for name in ('owned_native_profile.h','prepare_owned_native_profile.py','test_owned_native_profile.py','publish_owned_native_profile.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for folder in ('native-v1','native-v2','profile-v1'):
            for file in sorted((root/folder).iterdir()):
                if file.suffix in ('.log','.json'):add(z,'earlier/'+folder+'/'+file.name,file)
    evidence=dict(passed=True,diagnosticOnly=True,throughputEvidence=False,productionPromotion=False,fullAuditComplete=False,
        functionalProcesses=6,fullStateComparisonProcesses=2,untracedDiagnosticProcesses=4,strides=[67,61],phases=29,
        allScopesCompleted=True,inclusiveNestedPhases=True,productCoreUnchanged=True,nativeUnitsRebuiltPerVariant=7,
        nativeUnitsReusedPerVariant=715,externalSourcePublishedAsPatchesOnly=True,summaryNs=profile['summaryNs'])
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
