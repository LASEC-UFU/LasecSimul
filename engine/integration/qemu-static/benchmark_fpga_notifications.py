"""Measure real GHDL command roundtrips in all four old/new transport pairs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import statistics
import subprocess
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('campaign','output'):p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args();root=a.campaign.resolve();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    core=json.loads((root/'core/report.json').read_text());vpi=json.loads((root/'transport-flags/report.json').read_text())
    assert core['passed'] and vpi['passed']
    protected={str(root/'core/report.json'):sha(root/'core/report.json'),str(root/'transport-flags/report.json'):sha(root/'transport-flags/report.json')}
    for r in (core,vpi):
        for group in ('inputs','protected','artifacts'):
            for name,digest in r.get(group,{}).items():assert sha(name)==digest,name;protected[name]=digest
    old_dll=ROOT/'fpga/ghdl-vpi/build/win-x64/lasecsimul_vpi.dll';new_dll=Path(vpi['vpi'])
    before=root/'before/core/src/fpga/GhdlArenaBridge.cpp'
    before_manifest=json.loads((root/'before.json').read_text())
    assert sha(before)==before_manifest[str(ROOT/'core/src/fpga/GhdlArenaBridge.cpp')]
    legacy=out/'legacy-bridge.cpp'
    legacy.write_bytes(b'#include <chrono>\n#include <thread>\n'+before.read_bytes()+
        b'\nvoid lasecsimul::fpga::GhdlArenaBridge::waitForReply() const {std::this_thread::sleep_for(std::chrono::milliseconds(1));}\n')
    sources={n:ROOT/('core/src/fpga/'+n+'.cpp') for n in ('GhdlBackend','GhdlProcessManager','FpgaPortMapper','GhdlArenaBridge')}
    sources.update(benchmark=ROOT/'engine/tests/fpga_roundtrip_benchmark.cpp',legacy=legacy)
    inputs={str(f):sha(f) for f in [*sources.values(),old_dll,new_dll,before,root/'before.json',Path(__file__).resolve(),Path(__file__).with_name('test_service_api.py')]}
    own=out/'source';own.mkdir()
    for f in [*sources.values(),Path(__file__).resolve(),Path(__file__).with_name('test_service_api.py')]:shutil.copy2(f,own/f.name)
    env=vc_environment();env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    for name in list(env):
        if name.startswith(('LASECSIMUL_TEST_','LASECSIMUL_FPGA_')):env.pop(name)
    cc=Path(shutil.which('cl',path=env['PATH']));inputs[str(cc)]=sha(cc)
    commands=[];artifacts={};rows=[]
    def run(name,command,expected=0):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=90)
        commands.append(dict(name=name,command=command,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands)
        text=log.read_text(encoding='utf-8',errors='replace');assert r.returncode==expected,(name,text[-3000:])
        return text
    objects={}
    for name,source in sources.items():
        obj=out/(name+'.obj')
        text=run('compile-'+name,[cc,'/nologo','/std:c++20','/EHsc','/O2','/MD','/showIncludes',
            '/I'+str(ROOT/'core/include'),'/I'+str(ROOT/'core/src'),'/I'+str(ROOT/'core/src/fpga'),'/c',source,'/Fo'+str(obj)])
        for line in text.splitlines():
            match=re.match(r'Note: including file:\s+(.*)',line)
            if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
        objects[name]=obj;artifacts[str(obj)]=sha(obj)
    executables={}
    for name in ('legacy','notify'):
        exe=out/(name+'.exe')
        run('link-'+name,[cc,'/nologo','/Fe'+str(exe),*[objects[n] for n in ('GhdlBackend','GhdlProcessManager','FpgaPortMapper','benchmark')],
            objects['legacy' if name=='legacy' else 'GhdlArenaBridge']])
        executables[name]=exe;artifacts[str(exe)]=sha(exe)
    save(out/'epoch.json',dict(inputs=inputs,protected=protected,artifacts=artifacts,compilerJobs=1,testsSequential=True))
    for c in ('legacy','notify'):
        for v in ('legacy','notify'):
            name='negative-'+c+'-'+v
            text=run(name,[executables[c],old_dll if v=='legacy' else new_dll,out/(name+'-work'),256,'broken'],1)
            assert 'reply.outputChanges[0].portIndex' in text,name
    selections=[('legacy','legacy'),('notify','legacy'),('legacy','notify'),('notify','notify')]
    power=subprocess.check_output(['powercfg','/getactivescheme']);save(out/'power-before.json',dict(scheme=power.decode(errors='replace')))
    for pair in range(7):
        # Rotate the starting combination and reverse alternating rounds.
        order=selections[pair%4:]+selections[:pair%4]
        if pair%2:order=order[::-1]
        for c,v in order:
            name=f'{pair}-{c}-{v}'
            text=run(name,[executables[c],old_dll if v=='legacy' else new_dll,out/(name+'-work'),2048])
            result=json.loads(next(s.split('=',1)[1] for s in text.splitlines() if s.startswith('fpgaRoundtrip=')))
            assert result['passed'] and result['commands']==2048 and result['warmup']==64 and result['finalVirtualNs']==2112
            assert result['exactReplies'] and result['affinityRestored'] and result['stopped']
            rows.append(dict(pair=pair,core=c,vpi=v,**result));save(out/'runs.json',rows)
    after=subprocess.check_output(['powercfg','/getactivescheme']);save(out/'power-after.json',dict(scheme=after.decode(errors='replace')));assert power==after
    for name,h in {**inputs,**protected,**artifacts}.items():assert sha(name)==h,name
    stats={c+'-'+v:dict(medianWallSeconds=statistics.median(r['wallSeconds'] for r in rows if r['core']==c and r['vpi']==v),
        wallSeconds=[r['wallSeconds'] for r in rows if r['core']==c and r['vpi']==v]) for c,v in selections}
    paired=[next(r['wallSeconds'] for r in rows if r['pair']==i and r['core']==r['vpi']=='legacy') /
        next(r['wallSeconds'] for r in rows if r['pair']==i and r['core']==r['vpi']=='notify') for i in range(7)]
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,rows=rows,
        statistics=stats,pairedSpeedups=paired,medianPairedSpeedup=statistics.median(paired),negativeControls=4,
        standaloneProtocolBenchmark=True,mixedCircuitThroughputMeasured=False,compilerJobs=1,testsSequential=True,
        compilationDuringMeasurements=False,hostFrequencyControlled=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,statistics=stats,medianPairedSpeedup=statistics.median(paired))))


if __name__=='__main__':main()
