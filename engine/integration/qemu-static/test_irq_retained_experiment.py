"""Compare the closed-fixture retained pilot against same-Core unit stepping.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_irq_frontier_experiment.py')
    code=base.read_text(encoding='utf-8').replace('readOnlyFrontierExperiment','retainedPrefixExperiment')
    old="        assert states[0]==states[1],backend+' RAM differed'";assert code.count(old)==1
    code=code.replace(old,old+'''
        for state in states:
            for phase in ('warmCpu','endCpu'):
                assert len(state[phase]['regs'])==17 and state[phase]['logicalCycles']>0
                assert set(state[phase]['clock'])=={'nowPs','periodNum','denominator','phase','frequencyHz'}
''')
    code=code.replace('registerSnapshotCompared=False','registerSnapshotCompared=True')
    old="        if snapshot:row['stateSha256']=sha(state)";assert code.count(old)==1
    code=code.replace(old,'''        retained=[json.loads(line.split('=',1)[1]) for line in body.splitlines() if line.startswith('retainedFrontier=')]
        if variant=='candidate' and backend=='exclusive':
            assert len(retained)==1 and retained[0]['calls']>0 and retained[0]['applied']>0
            assert retained[0]['sealed']==retained[0]['applied']+retained[0]['discarded']
            row['retained']=retained[0]
'''+old)
    old="inputs={str(Path(__file__).resolve()):sha(__file__)}";assert code.count(old)==1
    code=code.replace(old,"inputs={str(Path(__file__).resolve()):sha(__file__),str(BASE.resolve()):sha(BASE)}")
    # The inherited diagnostic flag concerns a different experiment. Refuse
    # it instead of claiming that this pilot implemented those checks.
    code=code.replace('assert not args.verify_receipt or args.functional_only','assert not args.verify_receipt')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
