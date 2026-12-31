"""Verify diagnostic evidence without converting sampled timings to throughput.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from test_service_api import sha
from test_context_retirement import verify

ROOT=Path(__file__).resolve().parents[3]


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','native','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();read=lambda f:json.loads(Path(f).read_text())
    paths={name:root/folder/'report.json' for name,folder in
           (('profile','profile-v2'),('wake','wake-profile-v1'),('profile-runs','profile-campaign-v2'),('wake-runs','wake-campaign-v1'))}
    reports={name:read(file) for name,file in paths.items()};verify(read(a.native))
    for name,report in reports.items():
        assert report['passed'] and not report['throughputEvidence']
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
        for row in report['commands']:
            log=Path(row['log']);log=log if log.is_absolute() else paths[name].parent/log
            assert row['returncode']==0
            if 'sha256' in row:assert sha(log)==row['sha256']
            if 'logSha256' in row:assert sha(log)==row['logSha256']
    assert reports['wake']['wakeBoundaryForecast']
    for name in ('profile-runs','wake-runs'):
        results=reports[name]['results'];assert len(results)==3 and all(x['normalUnits']==60011 for x in results)
        assert reports[name]['fullRamRegistersClockAndMmioEqual'] and reports[name]['nestedPhaseTimesNotAdditive']
    for row in reports['wake-runs']['results']:
        refusal=[x for x in row['profile']['futures'] if x['pc']==0x0800012c]
        assert len(refusal)==1 and refusal[0]['units']==2 and refusal[0]['prepare']!=0 and refusal[0]['blocked']==1
    evidence=dict(passed=True,diagnosticProcesses=6,fullRamRegistersClockAndMmioEqual=True,unitPcs=[0x0800012c,0x08000132,0x08000134],
        unitCallsPerProcess=60011,baselinePumpCalls=120022,baselineExecuteCalls=80028,baselineResolveCalls=20017,
        wakeAttemptRunsTwoUnits=True,wakeAttemptPrefixRefused=True,unitCallsNotReduced=True,
        nestedTimingsNotAdditive=True,extraPcQueryForDiagnostics=True,throughputMeasured=False,
        nativeChanged=False,productionPromotion=False,target3xAchieved=False,fullAuditComplete=False)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def add(z,name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        add(z,'native/report.json',a.native)
        for name,file in paths.items():
            add(z,name+'/report.json',file);report=reports[name]
            for row in report['commands']:
                log=Path(row['log']);log=log if log.is_absolute() else file.parent/log;add(z,name+'/logs/'+log.name,log)
            for path in report.get('artifacts',{}):
                file=Path(path)
                if file.suffix in ('.cpp','.hpp','.h','.inc','.json'):add(z,name+'/artifacts/'+file.name,file)
        for name in ('profile-campaign-v2','wake-campaign-v1'):add(z,name+'/state.json',root/name/'state.json')
        for name in ('build_managed_hot_profile.py','build_managed_wake_probe.py','test_managed_hot_profile.py','managed_hot_profile.hpp','publish_managed_hot.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        add(z,'firmware/checked_irq.S',ROOT/'engine/benchmarks/firmware/stm32/checked_irq.S')
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):add(z,'pending-core-inputs/'+name,ROOT/'core/src'/name)
        for name in ('profile-v1','profile-campaign-v1'):
            for pattern in ('*.log','commands.json'):
                for file in (root/name).glob(pattern):add(z,'earlier/'+name+'/'+file.name,file)
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
