"""Run the same complete-state oracles with persistent write tracking.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_live_block.py');code=base.read_text(encoding='utf-8')
    assert code.count('native-v2')==3
    code=code.replace('native-v2','native-v4')
    old="(a.descriptor,Path(__file__),root/'native-v4/report.json',root/'clients-v1/report.json')";assert code.count(old)==1
    code=code.replace(old,"(a.descriptor,Path(__file__),BASE,root/'native-v4/report.json',root/'clients-v1/report.json')")
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
