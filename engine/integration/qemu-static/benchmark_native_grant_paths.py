"""Measure public ARM grant entry amortization without Core/MMIO/guest IRQ.
No production grant, firmware, event horizon or provider is changed.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime,timezone
import hashlib
import json
import os
from pathlib import Path
import shutil
import statistics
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
    for name in ('native','core-baseline','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--evidence-output',type=Path);p.add_argument('--history',type=Path,action='append',default=[])
    p.add_argument('--smoke',action='store_true');a=p.parse_args()
    assert not (a.smoke and a.evidence_output)
    native=json.loads(a.native.read_text(encoding='utf-8'));assert native['passed'] and not native.get('diagnosticHooks',False);verify(native)
    core=json.loads(a.core_baseline.read_text(encoding='utf-8'));assert core['passed']
    descriptor=Path(next(r for r in core['commands'] if r['name']=='native-client-0')['command'][2]).resolve()
    bound={Path(f).resolve():h for group in ('inputs','protected','artifacts','tools') for f,h in core.get(group,{}).items()};assert sha(descriptor)==bound[descriptor]
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);commands=[];runs=[];artifacts={};dependencies={}
    own=['engine/tests/cpu_grant_benchmark.c','engine/integration/qemu-static/benchmark_native_grant_paths.py',
         'engine/integration/qemu-static/native_packet_sdk.py','engine/integration/qemu-static/test_context_retirement.py','engine/integration/qemu-static/test_service_api.py']
    own+=['engine/cpu/include/lqemu/'+n for n in ('cpu.h','cpu_checked.h','cpu_service.h')]
    inputs={str((ROOT/n).resolve()):sha(ROOT/n) for n in own};inputs.update({str(a.native.resolve()):sha(a.native),str(a.core_baseline.resolve()):sha(a.core_baseline),str(descriptor):sha(descriptor)})
    # Bind the exact archived 1.714x record and its own runner source. The
    # field named "native" is timer dispatch, not a TCG/API invocation count.
    import re
    history_root=ROOT/'engine/integration/qemu-static/results'
    analysis_file=history_root/'2026-12-20-irq-171-analysis.json';analysis=json.loads(analysis_file.read_text(encoding='utf-8'))
    original=max(analysis['originals'],key=lambda row:row['rate']);original_file=ROOT/original['report']
    assert sha(original_file)==original['sha256'];original_report=json.loads(original_file.read_text(encoding='utf-8'))
    build_file=history_root/'2026-12-20-irq-idle-next-build.json';build=json.loads(build_file.read_text(encoding='utf-8'))
    snapshot_file=history_root/'2026-12-20-irq-idle-next-source-manifest.json';snapshot=json.loads(snapshot_file.read_text(encoding='utf-8'));source_zip=ROOT/snapshot['archive']
    assert build['passed'] and build['dllSha256']==original_report['hashes']['dll'] and sha(source_zip)==snapshot['sha256']
    with ZipFile(source_zip) as zip:historical_source=zip.read('engine/cpu/tcg/module_runner.c')
    source_digest=hashlib.sha256(historical_source).hexdigest()
    assert source_digest==snapshot['sources']['engine/cpu/tcg/module_runner.c']==build['ownSources']['engine/cpu/tcg/module_runner.c']
    assert b'module.idle_cycles, module.native_dispatches, module.changes' in historical_source
    lines=re.findall(r'\[LQEMU_OWNED\] detached[^\n]*',original_report['coreLog']);assert len(lines)==1
    counts={k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',lines[0])}
    historical=dict(originalRate=original['rate'],reportSha256=sha(original_file),buildSha256=sha(build_file),sourceArchiveSha256=sha(source_zip),runnerSourceSha256=source_digest,
        counts=counts,instructionsPerSlice=counts['instructions']/counts['slices'],nativeCounterMeaning='timer dispatches, not TCG or public API calls',
        originalOutlierRootCauseProven=False,sameWorkloadAsMicrobenchmark=False)
    for file in (analysis_file,original_file,build_file,snapshot_file,source_zip):inputs[str(file.resolve())]=sha(file)
    save(out/'historical.json',historical);(out/'historical-module_runner.c').write_bytes(historical_source)
    save(out/'epoch.json',dict(inputs=inputs,smoke=a.smoke))
    for name in own:
        target=out/'own-sources'/name;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(ROOT/name,target)
    def run(name,argv,cwd,env,expected=0):
        wall=time.perf_counter();start=datetime.now(timezone.utc).isoformat()
        r=subprocess.run(list(map(str,argv)),cwd=cwd,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=300)
        file=out/(name+'.log');file.write_bytes(r.stdout);commands.append(dict(name=name,command=list(map(str,argv)),cwd=str(cwd),returncode=r.returncode,
            expected=expected,startedUtc=start,elapsedSeconds=time.perf_counter()-wall,log=file.name,logSha256=sha(file)));save(out/'commands.json',commands)
        assert r.returncode==expected,(name,r.stdout.decode(errors='replace')[-1800:]);return r.stdout
    gcc=Path('C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe');msvc=vc_environment();clients={}
    for compiler in ('msvc','gcc'):
        folder=out/compiler;folder.mkdir();exe=folder/'grant.exe';source=ROOT/'engine/tests/cpu_grant_benchmark.c'
        env=dict(msvc) if compiler=='msvc' else dict(os.environ)
        if compiler=='gcc':
            env['PATH']=str(gcc.parent)+';'+env['PATH'];dep=folder/'client.d'
            command=[gcc,'-std=c11','-O2','-static','-municode','-I'+str(ROOT/'engine/cpu/include'),'-MD','-MF',str(dep),source,'-o',exe]
        else:
            dep=folder/'dependencies.json';command=[shutil.which('cl',path=env['PATH']),'/nologo','/std:c11','/O2','/D_CRT_SECURE_NO_WARNINGS',
                '/I'+str(ROOT/'engine/cpu/include'),source,'/Fe'+str(exe),'/Fo'+str(folder)+'/','/sourceDependencies',dep]
        run(compiler+'-build',command,folder,env);artifacts[str(exe)]=sha(exe);inputs[str(Path(command[0]).resolve())]=sha(command[0])
        if compiler=='msvc':files=json.loads(dep.read_text(encoding='utf-8-sig'))['Data']['Includes']
        else:
            body=re.split(r':\s+',dep.read_text().replace('\\\n',' '),maxsplit=1)[1]
            files=[re.sub(r'\\([ \t#])',r'\1',s).replace('$$','$') for s in re.findall(r'(?:\\[ \t#]|[^\s])+',body)]
        for name in files:
            file=Path(name);file=file.resolve() if file.is_absolute() else (folder/file).resolve();dependencies[str(file)]=sha(file)
        clients[compiler]=exe
    # All compilation finishes before controls and measurement. The same
    # uninstrumented DLL, descriptor and two-instruction loop serve all rows.
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational';power_before=subprocess.check_output(['powercfg','/getactivescheme']);rounds=1 if a.smoke else 7;amount=65536 if a.smoke else 4194304
    for compiler,exe in clients.items():
        for mode in ('exclusive','service'):
            for broken in (1,0):
                name=compiler+'-'+mode+('-negative' if broken else '-measured')
                body=run(name,[exe,native['provider'],descriptor,mode,amount,rounds,broken,4],out,env,65 if broken else 0)
                rows=[json.loads(line.split('=',1)[1]) for line in body.decode().splitlines() if line.startswith('nativeGrantBench=')]
                queries=[json.loads(line.split('=',1)[1]) for line in body.decode().splitlines() if line.startswith('nativeQueryBench=')]
                summaries=[json.loads(line.split('=',1)[1]) for line in body.decode().splitlines() if line.startswith('nativeGrantSummary=')];assert len(summaries)==1;summary=summaries[0]
                assert summary['handlesCleared'] and summary['affinityRestored']
                assert summary['passed']==(not broken) and summary['oracleRejected']==broken and summary['windows']==len(rows)
                assert len(rows)==(0 if broken else rounds*7)
                assert len(queries)==summary['queryWindows']==(0 if broken else rounds)
                for row in queries:
                    assert row['calls']==amount and row['before']==row['after']==amount+65536 and not row['guestInstructions'] and row['seconds']>0
                    row['nsPerCall']=row['seconds']*1e9/amount
                for row in rows:
                    assert row['instructions']==amount and row['cycles']==amount+65536 and row['r0']==(amount+65536)//2 and row['pc']==256 and not row['mmio']
                    assert row['calls']>=amount//row['grant'] and row['seconds']>0
                    row.update(nsPerInstruction=row['seconds']*1e9/amount,instructionsPerSecond=amount/row['seconds'],instructionsPerCall=amount/row['calls'])
                runs.append(dict(compiler=compiler,mode=mode,negative=bool(broken),summary=summary,rows=rows,queries=queries));save(out/'runs.json',runs)
    power_after=subprocess.check_output(['powercfg','/getactivescheme']);assert power_before==power_after
    stats=[];query_stats=[]
    for compiler in clients:
        for mode in ('exclusive','service'):
            rows=next(r['rows'] for r in runs if r['compiler']==compiler and r['mode']==mode and not r['negative'])
            queries=next(r['queries'] for r in runs if r['compiler']==compiler and r['mode']==mode and not r['negative'])
            values=[r['nsPerCall'] for r in queries];query_stats.append(dict(compiler=compiler,mode=mode,windows=len(queries),medianNsPerCall=statistics.median(values),minNsPerCall=min(values),maxNsPerCall=max(values)))
            for grant in (1,2,4,16,64,256,1024):
                group=[r for r in rows if r['grant']==grant];assert len(group)==rounds
                values=[r['nsPerInstruction'] for r in group]
                stats.append(dict(compiler=compiler,mode=mode,grant=grant,windows=len(group),medianNsPerInstruction=statistics.median(values),minNsPerInstruction=min(values),maxNsPerInstruction=max(values),
                    medianInstructionsPerCall=statistics.median(r['instructionsPerCall'] for r in group),shortCalls=sum(r['shortCalls'] for r in group)))
    for file,digest in {**inputs,**artifacts,**dependencies}.items():assert sha(file)==digest,file
    verify(native)
    report=dict(passed=True,smoke=a.smoke,inputs=inputs,artifacts=artifacts,dependencies=dependencies,commands=commands,runs=runs,statistics=stats,queryStatistics=query_stats,
        providerSha256=native['providerSha256'],historical=historical,rounds=rounds,instructionsPerWindow=amount,warmupInstructions=65536,ownerCpu=4,powerSchemeUnchanged=True,
        powerSchemeSha256=hashlib.sha256(power_before).hexdigest(),profilingDuringMeasurement=False,nativeRecompiled=False,coreGrantsChanged=False,
        fullSystemSpeedMeasured=False,irq100kMeasured=False,historical171CauseProven=False,fullAuditComplete=False)
    save(out/'report.json',report)
    if a.evidence_output:
        evidence=a.evidence_output.resolve();assert not evidence.exists();payload={};transcoded=[]
        def add(name,file):
            raw=Path(file).read_bytes()
            try:raw.decode('utf-8')
            except UnicodeDecodeError:
                assert name.endswith('.log');transcoded.append(dict(entry=name,originalSha256=sha(file),encoding='cp1252'));raw=raw.decode('cp1252').encode('utf-8')
            assert b'\0' not in raw and name not in payload;payload[name]=raw
        for name in ('report.json','epoch.json','commands.json','runs.json'):add('campaign/'+name,out/name)
        add('historical/application-counts.json',out/'historical.json');add('historical/module_runner.c',out/'historical-module_runner.c')
        for row in commands:assert sha(out/row['log'])==row['logSha256'];add('logs/'+row['log'],out/row['log'])
        for name in own:add('source/'+name,ROOT/name)
        for index,directory in enumerate(a.history):
            epoch=json.loads((directory/'epoch.json').read_text(encoding='utf-8'));expected={Path(file).resolve():digest for file,digest in epoch['inputs'].items()}
            for file in (directory/'own-sources').rglob('*'):
                if file.is_file():
                    relative=file.relative_to(directory/'own-sources');assert sha(file)==expected[(ROOT/relative).resolve()]
                    add('history/'+str(index)+'/source/'+relative.as_posix(),file)
            for file in directory.iterdir():
                if file.is_file() and file.suffix in ('.json','.log'):add('history/'+str(index)+'/'+file.name,file)
        evidence.mkdir(parents=True);archive=evidence/'evidencia-texto.zip'
        with ZipFile(archive,'w',compression=ZIP_DEFLATED,compresslevel=9) as zip:
            for name,raw in sorted(payload.items()):
                info=ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=ZIP_DEFLATED;zip.writestr(info,raw)
        with ZipFile(archive) as zip:assert zip.testzip() is None and all(zip.read(n)==raw for n,raw in payload.items())
        save(evidence/'manifesto.json',dict(passed=True,entries=len(payload),archive=archive.name,archiveSha256=sha(archive),entrySha256={n:hashlib.sha256(raw).hexdigest() for n,raw in sorted(payload.items())},transcodedLogs=transcoded,
            measuredWindows=rounds*28,queryWindows=rounds*4,negativeProcesses=4,providerSha256=native['providerSha256'],nativeRecompiled=False,coreGrantsChanged=False,
            fullSystemSpeedMeasured=False,irq100kMeasured=False,historical171CauseProven=False,sourceAndSdkBodiesIncluded=False,binariesIncluded=False,privatePcLogsIncluded=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,smoke=a.smoke,windows=rounds*28)))


if __name__=='__main__':main()
