import json, os, random, statistics, subprocess
from pathlib import Path
root=Path(__file__).resolve().parent
repo=root.parents[3]
baseline=repo/'docs/auditoria/execucao/r60-window-cap-profile/benchmark.exe'
candidate=root/'benchmark.exe'
dll=repo/'docs/auditoria/execucao/r45-atomic-mmio-run/lqemu-cpu-arm.dll'
descriptor=repo/'docs/auditoria/execucao/r59-current-core-irq100k/f411.lqchip'
firmware=repo/'docs/auditoria/execucao/r59-current-core-irq100k/firmware-100k.elf'
env=os.environ.copy(); env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
rows=[]
for pair in range(1,8):
    order=['base','candidate'] if pair%2 else ['candidate','base']
    for variant in order:
        exe=baseline if variant=='base' else candidate
        cmd=[str(exe),str(dll),str(descriptor),str(firmware),'500','100','100000','0','0','4','exclusive']
        result=subprocess.run(cmd,cwd=repo,env=env,text=True,encoding='utf-8',errors='replace',capture_output=True,timeout=90)
        (root/f'pair-{pair}-{variant}.stdout.log').write_text(result.stdout,encoding='utf-8')
        (root/f'pair-{pair}-{variant}.stderr.log').write_text(result.stderr,encoding='utf-8')
        if result.returncode: raise SystemExit(f'{variant} pair {pair} failed ({result.returncode}): {result.stderr}')
        line=next(line for line in result.stdout.splitlines() if line.startswith('checkedIrqBench='))
        record=json.loads(line.split('=',1)[1])
        if not record['passed'] or record['interrupts']!=50000 or record['profileEnabled']:
            raise SystemExit(f'bad result {variant} pair {pair}: {record}')
        rows.append({'pair':pair,'variant':variant,'factor':record['achievedFactor'],'wallSeconds':record['wallSeconds'],'hostCpuNs':record['hostCpuNs'],'interrupts':record['interrupts']})
    print(f'pair {pair} complete',flush=True)
ratios=[]
for i in range(1,8):
    base=next(r['factor'] for r in rows if r['pair']==i and r['variant']=='base')
    cand=next(r['factor'] for r in rows if r['pair']==i and r['variant']=='candidate')
    ratios.append(cand/base)
report={'pairs':7,'baselineMedian':statistics.median(r['factor'] for r in rows if r['variant']=='base'),'candidateMedian':statistics.median(r['factor'] for r in rows if r['variant']=='candidate'),'pairedRatioMedian':statistics.median(ratios),'gainPercent':(statistics.median(ratios)-1)*100,'pairedRatios':ratios,'rows':rows}
(root/'results.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
print(json.dumps({k:v for k,v in report.items() if k!='rows'},indent=2))
