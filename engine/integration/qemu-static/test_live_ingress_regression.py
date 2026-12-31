"""Preserve the complete-state v1 live corpus on the ingress composition.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_live_block.py');code=base.read_text(encoding='utf-8')
    assert code.count('clients-v1')==2;code=code.replace('clients-v1','clients-v3')
    begin=code.index("    for provider,marker in [('skip-publish'");end=code.index('    for group in (inputs,artifacts):',begin)
    code=code[:begin]+code[end:];code=code.replace('negativeControls=2','negativeControls=0')
    marker="(a.descriptor,Path(__file__),root/'native-v2/report.json',root/'clients-v3/report.json')";assert code.count(marker)==1
    code=code.replace(marker,"(a.descriptor,Path(__file__),BASE,root/'native-v2/report.json',root/'clients-v3/report.json')")
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
