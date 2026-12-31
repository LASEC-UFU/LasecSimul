"""Verify Scheduler-triggered recovery before unmodified late input actions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_live_ingress.py');code=base.read_text(encoding='utf-8')
    old="for name in ('experiment','descriptor','output')";assert code.count(old)==1
    code=code.replace(old,"for name in ('experiment','descriptor','output','native','clients')")
    code=code.replace("native=read(root/'native-v2/report.json');clients=read(root/'clients-v3/report.json')","native=read(a.native);clients=read(a.clients)")
    code=code.replace("read(root/'native-v2'/name/'report.json')","read(a.native.parent/name/'report.json')")
    code=code.replace("(a.descriptor,Path(__file__),root/'native-v2/report.json',root/'clients-v3/report.json')","(a.descriptor,Path(__file__),BASE,a.native,a.clients)")
    code=code.replace("'out.end_cycles==startCycles+expected'","'out.end_cycles==startCycles+expected'")
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
