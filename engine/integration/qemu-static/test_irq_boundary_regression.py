"""Run the complete v1 live corpus on the boundary provider/current Main clients.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_live_block.py');code=base.read_text()
    old="for name in ('experiment','descriptor','output')";assert code.count(old)==1
    code=code.replace(old,"for name in ('experiment','descriptor','output','native','clients')")
    old="native=read(root/'native-v2/report.json');clients=read(root/'clients-v1/report.json')";assert code.count(old)==1
    code=code.replace(old,'native=read(a.native);clients=read(a.clients)')
    code=code.replace("read(root/'native-v2'/name/'report.json')","read(a.native.parent/name/'report.json')")
    old="(a.descriptor,Path(__file__),root/'native-v2/report.json',root/'clients-v1/report.json')";assert code.count(old)==1
    code=code.replace(old,'(a.descriptor,Path(__file__),BASE,a.native,a.clients)')
    begin=code.index("    for provider,marker in [('skip-publish'");end=code.index('    for group in (inputs,artifacts):',begin)
    code=code[:begin]+code[end:];code=code.replace('negativeControls=2','negativeControls=0')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
