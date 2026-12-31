"""Complete live-state oracles plus exhaustive NVIC-prefix refusal control.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_live_block.py');code=base.read_text(encoding='utf-8')
    assert code.count('native-v2')==3;code=code.replace('native-v2','native-v7')
    old="(a.descriptor,Path(__file__),root/'native-v7/report.json',root/'clients-v1/report.json')";assert code.count(old)==1
    code=code.replace(old,"(a.descriptor,Path(__file__),BASE,root/'native-v7/report.json',root/'clients-v1/report.json')")
    old="('skip-guard','api->get_reg(cpu,0,&value,&bits)==-EBUSY')";assert code.count(old)==1
    # Only this mutant makes the exhaustive NVIC selftest accept architectural
    # byte changes. Its bind then refuses with EPROTO, failing the client's
    # expected invalid-binding EINVAL assertion before any guest work.
    code=code.replace(old,old+",('skip-prefix','live->bind(cpu,bindings,3,1)==-EINVAL')")
    code=code.replace('negativeControls=2','negativeControls=3')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
