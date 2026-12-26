"""Check complete replay receipts and deliberate snapshot-plan corruptions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
from native_packet_sdk import environment,sha,save


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('build','fast','diagnostic','reference','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--kind',choices=('irq','view'),required=True)
    args=parser.parse_args();paths={name:getattr(args,name).resolve() for name in ('build','fast','diagnostic','reference')}
    reports={name:json.loads(file.read_text()) for name,file in paths.items()}
    assert all(report['passed'] for report in reports.values())
    for name in ('fast','diagnostic'):
        assert reports[name]['functionalProcesses']==232 and reports[name]['publicAbiProcesses']==8 and reports[name]['fullStateEqual']
        for group in ('inputs','artifacts'):
            for file,digest in reports[name][group].items():assert sha(file)==digest,file
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    build=reports['build'];native=json.loads(Path(build['nativeReport']).read_text())
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    marker='irqWorkspaceSynthetic=512' if args.kind=='irq' else 'snapshotViewCompared=1'
    successes=[]
    for row in reports['diagnostic']['commands']:
        text=Path(row['log']).read_text(encoding='utf-8',errors='replace')
        if marker in text:
            assert text.count(marker)==1;successes.append(row['name'])
    assert len(successes)>=100
    sizes=[]
    if args.kind=='irq':
        for row in reports['diagnostic']['commands']:
            text=Path(row['log']).read_text(encoding='utf-8',errors='replace')
            sizes += re.findall(r'irqWorkspaceSynthetic=512 cpuBytes=(\d+) nvicBytes=(\d+)',text)
        assert len(sizes)==len(successes) and all(tuple(map(int,size))==(22080,4864) for size in sizes)
    selected={case['name']:case['kind'] for case in reports['reference']['cases']}
    commands=[];artifacts={}
    for mode in ('prefix','core'):
        row=next(row for row in reports['reference']['commands'] if selected.get(row['name'])=='loop' and
                 row['command'][4]==mode and str(row['command'][3])=='168000000' and str(row['command'][5])=='16')
        command=row['command'].copy();command[1]=build['providers']['corrupt']
        command[-2:]=[str(out/(mode+'.json')),str(out/(mode+'.ram'))]
        log=out/(mode+'.log')
        with log.open('wb') as stream:result=subprocess.run(command,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=120)
        expected='IRQ workspace reference mismatch' if args.kind=='irq' else 'snapshot view reference mismatch'
        assert result.returncode==1 and expected in log.read_text(encoding='utf-8',errors='replace'),log
        artifacts[str(log)]=sha(log);commands.append(dict(name=mode,command=command,returncode=result.returncode,log=str(log)))
    save(out/'report.json',dict(passed=True,inputs={str(file):sha(file) for file in (*paths.values(),Path(__file__).resolve())},
        artifacts=artifacts,commands=commands,negativeControls=2,diagnosticSavingProcesses=len(successes),
        syntheticComparisons=len(successes)*512 if args.kind=='irq' else 0,workspaceBytes=26944 if args.kind=='irq' else 0,
        functionalProcesses=464,publicAbiProcesses=16,productionProviderPromoted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,negativeControls=2,diagnosticSavingProcesses=len(successes))))


if __name__=='__main__':main()
