import json, os, random, statistics, subprocess
from pathlib import Path
root=Path(__file__).resolve().parent; repo=root.parents[3]
baseline=root/'benchmark-control.exe'; candidate=repo/'docs/auditoria/execucao/r65-owner-wakeup-ab/benchmark.exe'
dll=repo/'docs/auditoria/execucao/r45-atomic-mmio-run/lqemu-cpu-arm.dll'; descriptor=repo/'docs/auditoria/execucao/r59-current-core-irq100k/f411.lqchip'; firmware=repo/'docs/auditoria/execucao/r59-current-core-irq100k/firmware-100k.elf'
env=os.environ.copy(); env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
rows=[]
for pair in range(1,22):
    order=['base','candidate'] if pair%2 else ['candidate','base']
    for variant in order:
        exe=baseline if variant=='base' else candidate
        cmd=[str(exe),str(dll),str(descriptor),str(firmware),'500','100','100000','0','0','4','exclusive']
        result=subprocess.run(cmd,cwd=repo,env=env,text=True,encoding='utf-8',errors='replace',capture_output=True,timeout=90)
        (root/f'pair-{pair}-{variant}.stdout.log').write_text(result.stdout,encoding='utf-8')
        (root/f'pair-{pair}-{variant}.stderr.log').write_text(result.stderr,encoding='utf-8')
        if result.returncode: raise SystemExit(f'{variant} pair {pair} failed: {result.stderr}')
        record=json.loads(next(x for x in result.stdout.splitlines() if x.startswith('checkedIrqBench=')).split('=',1)[1])
        if not record['passed'] or record['interrupts']!=50000 or record['profileEnabled']: raise SystemExit('invalid benchmark output')
        rows.append({'pair':pair,'variant':variant,'factor':record['achievedFactor'],'wallSeconds':record['wallSeconds'],'hostCpuNs':record['hostCpuNs'],'interrupts':record['interrupts']})
    print(f'pair {pair} complete',flush=True)
ratios=[]
for pair in range(1,22):
    base=next(x['factor'] for x in rows if x['pair']==pair and x['variant']=='base')
    cand=next(x['factor'] for x in rows if x['pair']==pair and x['variant']=='candidate')
    ratios.append(cand/base)
rng=random.Random(62); boot=sorted(statistics.median(rng.choices(ratios,k=len(ratios))) for _ in range(50000))
report={'pairs':21,'baselineMedian':statistics.median(x['factor'] for x in rows if x['variant']=='base'),'candidateMedian':statistics.median(x['factor'] for x in rows if x['variant']=='candidate'),'pairedRatioMedian':statistics.median(ratios),'gainPercent':(statistics.median(ratios)-1)*100,'bootstrap95':[boot[1249],boot[48749]],'pairedRatios':ratios,'rows':rows}
(root/'results.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8'); print(json.dumps({k:v for k,v in report.items() if k!='rows'},indent=2))

\n