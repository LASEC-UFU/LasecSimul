"""Same binary/provider: force ordinary exits versus finish owned I/O in-slice.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_owner_deadlines.py');code=base.read_text()
    old="if not cache:env['LQEMU_TEST_DOMAIN_NO_DEADLINE_CACHE']='1'";assert code.count(old)==1
    code=code.replace(old,"if not cache:env['LQEMU_TEST_DOMAIN_FORCE_MMIO_EXIT']='1'")
    old="metrics['deadlineCacheEnabled']==cache";assert code.count(old)==1
    code=code.replace(old,"metrics['ownedMmioEnabled']==cache")
    old="functional[1]['deadlineScansLifetime']<functional[0]['deadlineScansLifetime']";assert code.count(old)==1
    code=code.replace(old,"functional[1]['runs']<functional[0]['runs']")
    old="inputs={str(f.resolve()):sha(f) for f in (Path(__file__),";assert code.count(old)==1
    code=code.replace(old,"inputs={str(f.resolve()):sha(f) for f in (BASE,Path(__file__),")
    code=code.replace('sameBinaryAndProvider=True,','sameBinaryAndProvider=True,ownedMmioComparison=True,')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
