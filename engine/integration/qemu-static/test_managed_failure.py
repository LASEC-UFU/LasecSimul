"""Require identified missing replay AND clean owner-affine native shutdown.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_managed_live_late.py');code=base.read_text()
    old='detected=r.returncode!=0 and not inputs and len(mismatches)==1 and mismatches[0][\'actual\']==0 and mismatches[0][\'expected\']>0'
    assert code.count(old)==1
    code=code.replace(old,old+''' and r.returncode==1 and 'TCG contexts released' in body and 'managed recovery omitted accepted prefix' in body and 'managedFailureCleanup=failed' not in body''')
    code=code.replace('inputActionPrevented=True','inputActionPrevented=True,cleanNativeShutdown=True,exceptionDeliveredToRuntime=True')
    old='managedRuntime=True,automaticPreEventRecovery=True,';assert code.count(old)==1
    code=code.replace(old,old+'handledRecoveryFailure=True,cleanNativeShutdownOnFailure=True,')
    old='(Path(__file__),a.build,a.campaign,a.native,a.control)';assert code.count(old)==1
    code=code.replace(old,'(Path(__file__),BASE,a.build,a.campaign,a.native,a.control)')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
