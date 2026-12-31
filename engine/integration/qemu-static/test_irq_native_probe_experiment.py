"""Compare real-TCG forecasting with the identical IRQ driver reference.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_irq_frontier_experiment.py')
    code=base.read_text(encoding='utf-8')
    assert code.count('readOnlyFrontierExperiment')==2
    code=code.replace('readOnlyFrontierExperiment','nativeProbeExperiment')
    code=code.replace('--verify-receipt','--verify-probe').replace('verify_receipt','verify_probe')
    code=code.replace('LQEMU_TEST_VERIFY_RUN_RECEIPT','LQEMU_TEST_VERIFY_NATIVE_FRONTIER')
    code=code.replace('Compare every aggregate receipt with separate native queries; never timed','Verify every probe restores full mapped memory, 17 registers and exact clock; never timed')
    code=code.replace('aggregateReceiptsComparedWithSeparateQueries','nativeProbesRestoredAndVerified')
    old="    assert reports['candidate']['nativeProbeExperiment'] and not reports['candidate']['productionPromotion']";assert code.count(old)==1
    code=code.replace(old,old+"\n    assert reports['candidate']['nativeProbeCpuSnapshots'] and reports['baseline']['nativeProbeCpuSnapshots']")
    old="        assert states[0]==states[1],backend+' RAM differed'";assert code.count(old)==1
    code=code.replace(old,old+"""
        for state in states:
            for phase in ('warmCpu','endCpu'):
                assert len(state[phase]['regs'])==17 and state[phase]['logicalCycles']>0
                assert set(state[phase]['clock'])=={'nowPs','periodNum','denominator','phase','frequencyHz'}
            assert state['endCpu']['logicalCycles']>state['warmCpu']['logicalCycles']
""")
    code=code.replace('registerSnapshotCompared=False','registerSnapshotCompared=True')
    old="        if snapshot:row['stateSha256']=sha(state)";assert code.count(old)==1
    code=code.replace(old,"""        probes=[json.loads(line.split('=',1)[1]) for line in body.splitlines() if line.startswith('nativeFrontierProbe=')]
        if variant=='candidate' and backend=='exclusive':
            assert len(probes)==1 and probes[0]['calls']>0 and probes[0]['opened']==probes[0]['restored']
            if args.verify_probe:assert probes[0]['verified']==probes[0]['calls']
            else:assert probes[0]['verified']==0
            row['nativeProbe']=probes[0]
"""+old)
    old="inputs={str(Path(__file__).resolve()):sha(__file__)}";assert code.count(old)==1
    code=code.replace(old,"inputs={str(Path(__file__).resolve()):sha(__file__),str(BASE.resolve()):sha(BASE)}")
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
