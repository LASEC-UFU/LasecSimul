"""Paired private-boundary ablations, with full exclusive CPU snapshots.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_irq_frontier_experiment.py');code=base.read_text()
    code=code.replace('readOnlyFrontierExperiment','livePrefixExperiment')
    old="    parser.add_argument('--functional-only'";assert code.count(old)==1
    code=code.replace(old,"    parser.add_argument('--baseline-provider',type=Path)\n"+old)
    old="    for name in ('candidate','baseline'):";assert code.count(old)==1
    code=code.replace(old,"    if args.baseline_provider:protected[str(args.baseline_provider.resolve())]=sha(args.baseline_provider)\n"+old)
    old='str(args.provider.resolve()),*template[2:10]';assert code.count(old)==1
    code=code.replace(old,"str((args.baseline_provider if variant=='baseline' and args.baseline_provider else args.provider).resolve()),*template[2:10]")
    old="        if snapshot:row['stateSha256']=sha(state)";assert code.count(old)==1
    code=code.replace(old,'''        live=[json.loads(line.split('=',1)[1]) for line in body.splitlines() if line.startswith('liveFrontier=')]
        if live:
            assert len(live)==1 and live[0]['opened']==live[0]['accepted']+live[0]['aborted']
            row['live']=live[0]
'''+old)
    old="        assert states[0]==states[1],backend+' RAM differed'";assert code.count(old)==1
    code=code.replace(old,old+'''
        for state in states:
            for phase in ('warmCpu','endCpu'):
                assert len(state[phase]['regs'])==17 and state[phase]['logicalCycles']>0
                assert state[phase]['fullSnapshotAvailable']==(backend=='exclusive')
                if backend=='exclusive':assert len(state[phase]['fullSnapshotHex'])>576
                else:assert not state[phase]['fullSnapshotHex']
''')
    code=code.replace('registerSnapshotCompared=False','registerSnapshotCompared=True,fullPublicExclusiveSnapshotCompared=True')
    old="inputs={str(Path(__file__).resolve()):sha(__file__)}";assert code.count(old)==1
    code=code.replace(old,"inputs={str(Path(__file__).resolve()):sha(__file__),str(BASE.resolve()):sha(BASE)}")
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
