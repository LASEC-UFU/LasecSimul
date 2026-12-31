"""Run live IRQ functional oracles with independent receipt clock/counter checks.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_irq_live_experiment.py');code=base.read_text(encoding='utf-8')
    marker="    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__))";assert code.count(marker)==1
    code=code.replace(marker,"""    code=code.replace('assert not args.verify_receipt','assert not args.verify_receipt or args.functional_only')
    code=code.replace("code=base.read_text(encoding='utf-8').replace('readOnlyFrontierExperiment','livePrefixExperiment')",
        "code=base.read_text(encoding='utf-8').replace('readOnlyFrontierExperiment','livePrefixExperiment').replace('LQEMU_TEST_VERIFY_RUN_RECEIPT','LQEMU_TEST_VERIFY_LIVE_ACCOUNT')")
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__))""")
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__))
