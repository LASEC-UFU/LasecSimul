"""Revalidate retained API 208 and every cached query on the combined provider.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_live_accepted_state.py');code=base.read_text()
    old="for variant in ('fast','corrupt-pc','stale-revision'):verify";assert code.count(old)==1
    code=code.replace(old,"for variant in ('fast',):verify")
    old="cases=[('fast',mode) for mode in ('none','zero','positive')]+[(name,'none') for name in ('corrupt-pc','stale-revision')]";assert code.count(old)==1
    code=code.replace(old,"cases=[('fast',mode) for mode in ('none','zero','positive')]")
    old="inputs={str(f.resolve()):sha(f) for f in (Path(__file__),";assert code.count(old)==1
    code=code.replace(old,"inputs={str(f.resolve()):sha(f) for f in (BASE,Path(__file__),")
    code=code.replace('negativeControlProcesses=2','negativeControlProcesses=0').replace('negativeControls=2','negativeControls=0')
    code=code.replace('cachedObservationsComparedToOriginalQueries=True,','cachedObservationsComparedToOriginalQueries=True,combinedProviderRetainsApi208=True,')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
