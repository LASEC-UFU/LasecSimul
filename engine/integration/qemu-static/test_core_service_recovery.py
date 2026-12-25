"""Verify Core service pre-create recovery with GCC/MSVC and unchanged ARM DLL.
Fault DLLs are ABI fixtures, not hardware or native-bootstrap acceptance.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime,timezone
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
from zipfile import ZipFile,ZipInfo,ZIP_DEFLATED
from native_packet_sdk import sha,save
from test_context_retirement import verify
from test_service_api import vc_environment

ROOT=Path(__file__).resolve().parents[3]


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','core-baseline','output','evidence-output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[])
    p.add_argument('--previous-revision',default='31fe4f770cc5ffc1803ab35714640e10fcdc1dac')
    p.add_argument('--reset-hz',type=int,default=16000000)
    a=p.parse_args();out=a.output.resolve();evidence=a.evidence_output.resolve();assert not out.exists() and not evidence.exists()
    native=json.loads(a.native.read_text(encoding='utf-8'));verify(native);assert native['passed'] and not native.get('diagnosticHooks',False)
    core=json.loads(a.core_baseline.read_text(encoding='utf-8'));assert core['passed']
    row=next(r for r in core['commands'] if r['name']=='native-client-0');descriptor=Path(row['command'][2]).resolve()
    bound={Path(f).resolve():h for group in ('inputs','protected','artifacts','tools') for f,h in core.get(group,{}).items()}
    assert sha(descriptor)==bound[descriptor]
    own=['core/src/mcu/lqemu/CheckedCpuService.cpp','core/src/mcu/lqemu/CheckedCpuService.hpp',
         'core/src/mcu/lqemu/CheckedCpuSession.cpp','core/src/mcu/lqemu/CheckedCpuSession.hpp',
         'core/test/core/mcu/CheckedCpuServiceFailureProvider.cpp','core/test/core/mcu/CheckedCpuServiceFailureTest.cpp',
         'core/test/core/mcu/CheckedCpuServiceTest.cpp','engine/tests/cpu_service_clock_client.cpp','engine/core/include/lqemu/time.h',
         'engine/integration/qemu-static/test_core_service_recovery.py',
         'engine/integration/qemu-static/test_service_api.py','engine/integration/qemu-static/test_context_retirement.py',
         'engine/integration/qemu-static/native_packet_sdk.py']
    own+=['engine/cpu/include/lqemu/'+n for n in ('cpu.h','cpu_checked.h','cpu_service.h','cpu_service_time.h','cpu_clock.h','cpu_idle.h','cpu_step.h','cpu_step_events.h')]
    inputs={str((ROOT/name).resolve()):sha(ROOT/name) for name in own}
    inputs.update({str(a.native.resolve()):sha(a.native),str(a.core_baseline.resolve()):sha(a.core_baseline),str(descriptor):sha(descriptor)})
    out.mkdir(parents=True);commands=[];cases=[];artifacts={}
    save(out/'epoch.json',dict(inputs=inputs))
    snapshots=out/'own-sources'
    for name in own:
        file=snapshots/name;file.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(ROOT/name,file);assert sha(file)==inputs[str((ROOT/name).resolve())]
    revision=subprocess.check_output(['git','rev-parse','--verify',a.previous_revision+'^{commit}'],cwd=ROOT).decode().strip()
    previous=out/'previous';previous.mkdir();old=previous/'CheckedCpuService.cpp'
    old.write_bytes(subprocess.check_output(['git','show',revision+':core/src/mcu/lqemu/CheckedCpuService.cpp'],cwd=ROOT));old_sha=sha(old)
    def run(name,command,env,marker=None,success=True):
        wall=time.perf_counter();started=datetime.now(timezone.utc).isoformat()
        result=subprocess.run(list(map(str,command)),cwd=out,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=180)
        log=out/(name+'.log');log.write_bytes(result.stdout)
        record=dict(name=name,command=list(map(str,command)),returncode=result.returncode,successExpected=success,startedUtc=started,
            elapsedSeconds=time.perf_counter()-wall,log=log.name,logSha256=sha(log));commands.append(record);save(out/'commands.json',commands)
        assert (result.returncode==0 if success else result.returncode!=0) and (marker is None or marker in result.stdout),(name,result.stdout.decode(errors='replace')[-2500:])
        return result.stdout
    msvc=vc_environment();gcc=Path('C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe')
    include=[ROOT/'core/src',ROOT/'core/include',ROOT/'core/src/mcu/lqemu',ROOT/'engine/cpu/include',ROOT/'engine/core/include']
    current=ROOT/'core/src/mcu/lqemu/CheckedCpuService.cpp';fixture_source=ROOT/'core/test/core/mcu/CheckedCpuServiceFailureProvider.cpp'
    failure_source=ROOT/'core/test/core/mcu/CheckedCpuServiceFailureTest.cpp'
    for compiler in ('msvc','gcc'):
        directory=out/compiler;directory.mkdir();env=dict(os.environ) if compiler=='gcc' else dict(msvc)
        if compiler=='gcc':env['PATH']=str(gcc.parent)+';'+env['PATH']
        def build(name,sources,dll=False):
            folder=directory/name;folder.mkdir();file=folder/(name+('.dll' if dll else '.exe'))
            if compiler=='gcc':
                command=[gcc,'-std=c++20','-O2',*['-I'+str(f) for f in include]]
                command+=['-shared','-static'] if dll else ['-static','-municode']
                command += [*sources,'-o',file]
            else:
                command=[shutil.which('cl',path=env['PATH']),'/nologo','/std:c++20','/EHsc','/O2','/D_CRT_SECURE_NO_WARNINGS',
                    *['/I'+str(f) for f in include],*sources,'/Fe'+str(file),'/Fo'+str(folder)+'/',*(['/LD'] if dll else [])]
            run(compiler+'-build-'+name,command,env);artifacts[str(file)]=sha(file);return file
        fixture=build('fixture',[fixture_source],True)
        client=build('recovery',[current,failure_source])
        previous_client=build('previous',[old,failure_source])
        native_client=build('native',[current,ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp',ROOT/'core/test/core/mcu/CheckedCpuServiceTest.cpp'])
        clock_client=build('clock',[current,ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp',ROOT/'engine/tests/cpu_service_clock_client.cpp'])
        for cores in (1,2):
            for mode in range(9):
                if cores==2 and mode==5:continue # two-core host has no clock table
                name=compiler+'-recovery-%d-%d'%(cores,mode);target=directory/(name+'.dll')
                if mode:shutil.copy2(fixture,target)
                run(name,[client,fixture,target,mode,cores],env,b'SERVICE_HOST_RECOVERY')
                cases.append(dict(name=name,kind='fixture',compiler=compiler,cores=cores,mode=mode,passed=True));save(out/'cases.json',cases)
        for mode in (0,6,7,8):
            name=compiler+'-previous-%d'%mode;target=directory/(name+'.dll')
            if mode:shutil.copy2(fixture,target)
            run(name,[previous_client,fixture,target,mode,1],env,b'SERVICE_HOST_RECOVERY' if mode==8 else b'check failed:',mode==8)
            cases.append(dict(name=name,kind='previous-positive' if mode==8 else 'previous-defect-detected',compiler=compiler,passed=True));save(out/'cases.json',cases)
        for clock in ('legacy','rational'):
            settings=dict(env)
            for key in list(settings):
                if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):settings.pop(key)
            settings['LASECSIMUL_LQEMU_CLOCK']=clock
            for mode in ('normal','frontier','throw'):
                name=compiler+'-native-'+clock+'-'+mode
                body=run(name,[native_client,native['provider'],descriptor,mode],settings,b'CORE_SERVICE sessions=65 cores=2 reusable=1')
                assert b'terminalClosed=1' in body and b'outputPreserved=1 ownerRefused=1 readOnly=1' in body
                cases.append(dict(name=name,kind='native',compiler=compiler,clock=clock,mode=mode,passed=True));save(out/'cases.json',cases)
            name=compiler+'-clock-'+clock;mode='normal' if clock=='rational' else 'legacy'
            body=run(name,[clock_client,native['provider'],descriptor,a.reset_hz,mode],settings,b'serviceClock rounds=3')
            assert b'outputs=preserved owner=checked cleanup=closed' in body
            cases.append(dict(name=name,kind='clock',compiler=compiler,clock=clock,passed=True));save(out/'cases.json',cases)
    for file,digest in {**inputs,**artifacts}.items():assert sha(file)==digest,file
    verify(native);assert sha(old)==old_sha
    assert len(cases)==58 and sum(c['kind']=='fixture' for c in cases)==34 and sum(c['kind']=='native' for c in cases)==12
    assert sum(c['kind']=='clock' for c in cases)==4
    report=dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,cases=cases,fixtureProcesses=34,
        previousDefectsDetected=6,previousStartRetryProcesses=2,nativeProcesses=12,nativeLogicalSessions=780,clockProcesses=4,clockLogicalSessions=12,
        previousRevision=revision,previousSourceSha256=old_sha,providerSha256=native['providerSha256'],nativeRecompiled=False,
        fullCoreRebuilt=False,nativePartialBootstrapRecoveryAccepted=False,runtimeRestartAccepted=False,fullR01Complete=False,fullAuditComplete=False)
    save(out/'report.json',report);payload={};transcoded=[]
    def add(name,file):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix=='.log'
            transcoded.append(dict(entry=name,originalSha256=sha(file),encoding='cp1252'));raw=raw.decode('cp1252').encode('utf-8')
        assert b'\0' not in raw and name not in payload;payload[name]=raw
    for name in ('report.json','commands.json','cases.json','epoch.json'):add('campaign/'+name,out/name)
    for row in commands:assert sha(out/row['log'])==row['logSha256'];add('logs/'+row['log'],out/row['log'])
    add('previous/CheckedCpuService.cpp',old)
    for name in own:add('source/'+name,ROOT/name)
    for i,directory in enumerate(a.history):
        for file in directory.iterdir():
            if file.is_file() and file.suffix in ('.json','.log','.py','.cpp'):add('history/'+str(i)+'/'+file.name,file)
    evidence.mkdir(parents=True);archive=evidence/'evidencia-texto.zip'
    with ZipFile(archive,'w',compression=ZIP_DEFLATED,compresslevel=9) as zip:
        for name,raw in sorted(payload.items()):
            info=ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=ZIP_DEFLATED;zip.writestr(info,raw)
    with ZipFile(archive) as zip:assert zip.testzip() is None and all(zip.read(name)==raw for name,raw in payload.items())
    save(evidence/'manifesto.json',dict(passed=True,entries=len(payload),archive=archive.name,archiveSha256=sha(archive),
        entrySha256={n:hashlib.sha256(raw).hexdigest() for n,raw in sorted(payload.items())},transcodedLogs=transcoded,fixtureProcesses=34,previousDefectsDetected=6,
        previousStartRetryProcesses=2,nativeProcesses=12,nativeLogicalSessions=780,clockProcesses=4,clockLogicalSessions=12,providerSha256=native['providerSha256'],
        nativeRecompiled=False,fullCoreRebuilt=False,sourceAndSdkBodiesIncluded=False,binariesIncluded=False,privatePcLogsIncluded=False,
        nativePartialBootstrapRecoveryAccepted=False,runtimeRestartAccepted=False,fullR01Complete=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,fixtureProcesses=34,nativeProcesses=12,previousDefectsDetected=6,entries=len(payload))))


if __name__=='__main__':main()
