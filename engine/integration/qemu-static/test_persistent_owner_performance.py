"""Same binary/provider, ordinary operations versus bounded owner entry.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from prepare_compact_frame import replace


if __name__=='__main__':
    base=Path(__file__).with_name('test_owner_deadlines.py');code=base.read_text()
    code=replace(code,"if not cache:env['LQEMU_TEST_DOMAIN_NO_DEADLINE_CACHE']='1'","if not cache:env['LQEMU_TEST_DOMAIN_PUBLIC_CALLS']='1'")
    code=replace(code,"metrics['deadlineCacheEnabled']==cache","metrics['persistentOwnerEnabled']==cache")
    code=replace(code,"functional[1]['deadlineScansLifetime']<functional[0]['deadlineScansLifetime']",
        "functional[1]['ownerEntriesLifetime']==2 and functional[0]['ownerEntriesLifetime']==0")
    code=replace(code,'sameBinaryAndProvider=True,','sameBinaryAndProvider=True,persistentOwnerComparison=True,')
    code=replace(code,'inputs={str(f.resolve()):sha(f) for f in (Path(__file__),','inputs={str(f.resolve()):sha(f) for f in (BASE,Path(__file__),')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
