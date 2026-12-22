"""Seven interleaved same-binary pairs: retained per-cycle idle versus planning.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,statistics,subprocess,time
from pathlib import Path
from test_service_api import ROOT,sha,save

def main():
    if not __debug__:raise SystemExit('Benchmark verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--built',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    built=json.loads((a.built/'report.json').read_text(encoding='utf-8'));assert built['passed'] and built['smoke']
    inputs=json.loads((a.built/'inputs.json').read_text(encoding='utf-8'))
    inputs[str((a.built/'benchmark.exe').resolve())]=built['binarySha256']
    for name,digest in built['firmwareSha256'].items():inputs[str((a.built/name).resolve())]=digest
    inputs[str(Path(__file__).resolve())]=sha(__file__)
    def verify():
        for name,digest in inputs.items():assert sha(name)==digest,name
    verify();save(a.output/'inputs.json',inputs);(a.output/'runner.py').write_bytes(Path(__file__).read_bytes())
    source=json.loads((a.built/'commands.json').read_text(encoding='utf-8'))
    templates={int(row['name'].split('-')[-1]):row['command'] for row in source if row['name'].startswith('measured-0-')}
    assert set(templates)=={1000,10000,100000}
    rows=[];commands=[];env=dict(os.environ);env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def context():
        cpu=subprocess.check_output(['powershell','-NoProfile','-Command',
             'Get-CimInstance Win32_Processor | Select-Object Name,NumberOfCores,NumberOfLogicalProcessors,MaxClockSpeed | ConvertTo-Json -Compress']).decode('utf-8',errors='replace')
        power=subprocess.check_output(['powercfg','/getactivescheme']).decode(errors='replace')
        return dict(cpu=cpu,powerScheme=power,logicalCpus=os.cpu_count(),ownerCpu=4)
    before=context();save(a.output/'host-before.json',before)
    def case(rate,mode,name,profile=False):
        cmd=templates[rate][:];cmd[4]=str({1000:1000,10000:500,100000:100}[rate]);cmd[-2]='1' if profile else '0';env['LASECSIMUL_LQEMU_IDLE_HORIZON']=mode
        row=dict(name=name,command=cmd,idleHorizon=mode,clock='rational');commands.append(row);save(a.output/'commands.json',commands)
        start=time.monotonic()
        with (a.output/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=120)
        row.update(returncode=r.returncode,seconds=time.monotonic()-start);save(a.output/'commands.json',commands);assert not r.returncode,name
        text=(a.output/(name+'.log')).read_text(encoding='utf-8',errors='replace')
        assert 'quarantined' not in text and 'shutdown failed' not in text
        result=json.loads(next(line.split('=',1)[1] for line in text.splitlines() if line.startswith('checkedIrqBench=')))
        assert result['passed'] and result['affinityRestored'] and result['profileEnabled']==profile
        assert result['interrupts']*1000000000==rate*result['measuredVirtualNs']
        return dict(name=name,idleHorizon=mode,**result)
    for round in range(7):
        for rate in ((1000,10000,100000) if round%2 else (100000,10000,1000)):
            for mode in (('0','1') if round%2==0 else ('1','0')):
                rows.append(case(rate,mode,f'pair-{round}-{rate}-{mode}'));save(a.output/'runs.json',rows)
    diagnostics=[case(100000,mode,'profile-'+mode,True) for mode in ('0','1')]
    assert diagnostics[0]['events']>0 and diagnostics[1]['events']*4<diagnostics[0]['events'],'idle optimization was not exercised'
    after=context();save(a.output/'host-after.json',after);assert before['powerScheme']==after['powerScheme'];verify()
    stats={}
    for rate in (1000,10000,100000):
        rates={mode:[r['achievedFactor'] for r in rows if r['irqHz']==rate and r['idleHorizon']==mode] for mode in ('0','1')}
        medians={mode:statistics.median(values) for mode,values in rates.items()}
        stats[str(rate)]=dict(rates=rates,medianFactors=medians,gain=medians['1']/medians['0'])
    save(a.output/'report.json',dict(passed=True,functionalRunsPassed=True,comparisons=21,measurements=42,
         sameBinaries=True,binarySha256=built['binarySha256'],providerSha256=built['providerSha256'],
         statistics=stats,diagnostics=diagnostics,measuredRows=rows,clockHz=16000000,
         historicalRegressionResolved=False,globalSpeedAcceptance=False))
    print(json.dumps(dict(passed=True,output=str(a.output),statistics=stats)))
if __name__=='__main__':main()
