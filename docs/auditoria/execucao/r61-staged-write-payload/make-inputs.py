import hashlib,json
from pathlib import Path
root=Path.cwd(); rel='docs/auditoria/execucao/r61-staged-write-payload'
files=['engine/tests/core_checked_irq_bench.cpp','docs/auditoria/execucao/r60-window-cap-profile/README.md','docs/auditoria/execucao/r60-window-cap-profile/verify.py','docs/auditoria/execucao/r61-staged-write-payload/candidate.patch','docs/auditoria/execucao/r61-staged-write-payload/build-command.txt','docs/auditoria/execucao/r61-staged-write-payload/campaign.py','docs/auditoria/execucao/r61-staged-write-payload/campaign-more.py']
def sha(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()
external=['docs/auditoria/execucao/r60-window-cap-profile/benchmark.exe','docs/auditoria/execucao/r61-staged-write-payload/benchmark.exe','docs/auditoria/execucao/r45-atomic-mmio-run/lqemu-cpu-arm.dll','docs/auditoria/execucao/r59-current-core-irq100k/f411.lqchip','docs/auditoria/execucao/r59-current-core-irq100k/firmware-100k.elf']
obj={'environment':{'clock':'rational','idleHorizon':'1','skipEmptyPump':'1','durationMs':500,'warmupMs':100,'irqHz':100000,'ownerCpu':4,'requestedFactor':'Livre','profiling':False,'pairs':21},'baselineCommit':'5995fe53e','files':[{'path':p,'sha256':sha(p)} for p in files],'externalFiles':[{'path':str((root/p).resolve()),'sha256':sha(p)} for p in external]}
Path(rel+'/inputs.json').write_text(json.dumps(obj,indent=2)+'\n',encoding='utf-8')
