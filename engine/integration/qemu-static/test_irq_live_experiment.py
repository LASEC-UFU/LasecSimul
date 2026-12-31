"""Compare the static two-plane Core IRQ pilot with same-provider stepping.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_irq_retained_experiment.py')
    code=base.read_text(encoding='utf-8')
    # Reuse the same RAM, register/clock, MMIO and alternating-pair oracles.
    # Replace only the candidate identity and its private lifecycle counters.
    code=code.replace("code=base.read_text(encoding='utf-8').replace('readOnlyFrontierExperiment','retainedPrefixExperiment')",
        "code=base.read_text(encoding='utf-8').replace('readOnlyFrontierExperiment','livePrefixExperiment')")
    code=code.replace("line.startswith('retainedFrontier=')","line.startswith('liveFrontier=')")
    code=code.replace("['applied']","['accepted']").replace("['sealed']","['opened']").replace("['discarded']","['aborted']")
    code=code.replace("row['retained']","row['live']")
    code=code.replace("str(BASE.resolve()):sha(BASE)","str(BASE.resolve()):sha(BASE),str(Path(__file__).with_name('test_irq_retained_experiment.py').resolve()):sha(Path(__file__).with_name('test_irq_retained_experiment.py'))")
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__))
