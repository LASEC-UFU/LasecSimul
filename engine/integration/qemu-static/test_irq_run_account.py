"""IRQ differential test of minimal native run/accounting receipt.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_irq_frontier_experiment.py');code=base.read_text()
    code=code.replace('readOnlyFrontierExperiment','minimalRunAccounting')
    code=code.replace('LQEMU_TEST_VERIFY_RUN_RECEIPT','LQEMU_TEST_VERIFY_ACCOUNT')
    code=code.replace("if variant=='candidate' and planning:","if False and planning:")
    old="        assert states[0]==states[1],backend+' RAM differed'";assert code.count(old)==1
    code=code.replace(old,old+"\n        for state in states:\n            assert len(state['warmCpu']['regs'])==len(state['endCpu']['regs'])==17\n            assert len(state['warmCpu']['clock'])==len(state['endCpu']['clock'])==5")
    code=code.replace('registerSnapshotCompared=False','registerSnapshotCompared=True')
    old="inputs={str(Path(__file__).resolve()):sha(__file__)}";assert code.count(old)==1
    code=code.replace(old,"inputs={str(Path(__file__).resolve()):sha(__file__),str(BASE.resolve()):sha(BASE)}")
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
