"""Repeat the same three-way campaign with one-second virtual timed windows.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from prepare_compact_frame import replace


if __name__=='__main__':
    base=Path(__file__).with_name('test_persistent_owner.py');code=base.read_text()
    code=replace(code,"duration='1' if spinRun else '100';","duration='1' if spinRun else ('100' if snapshot or control else '1000');")
    code=replace(code,"            duration,duration,'1024'", "            '1' if spinRun else '100',duration,'1024'")
    code=replace(code,'measuredWindows=21,','measuredWindows=21,measuredWindowVirtualNs=1000000000,')
    code=replace(code,'inputs={str(f.resolve()):sha(f) for f in (Path(__file__),','inputs={str(f.resolve()):sha(f) for f in (BASE,Path(__file__),')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
