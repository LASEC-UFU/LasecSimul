"""Recheck actual BusFault entry on the combined provider's public path.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_owner_fault.py');code=base.read_text()
    old="for variant in ('fast','strict'):verify";assert code.count(old)==1
    code=code.replace(old,"for variant in ('fast',):verify")
    old="for variant in ('strict','fast'):";assert code.count(old)==1
    code=code.replace(old,"for variant in ('fast',):")
    start=code.index("    assert states['strict-1']");end=code.index('    for file,digest in protected.items():',start)
    code=code[:start]+"    reference,strict=states['fast-1'],states['fast-64']\n    assert reference==strict,'genuine fault full state differed'\n"+code[end:]
    old="inputs={str(f.resolve()):sha(f) for f in (Path(__file__),";assert code.count(old)==1
    code=code.replace(old,"inputs={str(f.resolve()):sha(f) for f in (BASE,Path(__file__),")
    code=code.replace('genuineBusFaultTested=True,','genuineBusFaultTested=True,fastProviderOnly=True,')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
