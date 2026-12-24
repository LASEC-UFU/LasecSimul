"""Bind the exact clock-comparison change into a fresh native source packet.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import shutil
from test_service_api import ROOT,sha,save
from test_context_retirement import verify


EXTRA='''    /* Equal units compare their numerators directly. Zero has no fractional
     * part in any denominator. Keep validation before both exact shortcuts. */
    if (a->hz == b->hz) return (a->phase > b->phase) - (a->phase < b->phase);
    if (!a->phase || !b->phase) return (a->phase != 0) - (b->phase != 0);
'''


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('packet','native','contract','output'):p.add_argument('--'+key,type=Path,required=True)
    a=p.parse_args()
    for key in ('packet','native','contract','output'):setattr(a,key,getattr(a,key).resolve())
    native=json.loads(a.native.read_text(encoding='utf-8'));contract=json.loads(a.contract.read_text(encoding='utf-8'))
    assert native['passed'] and not native['nativeObjectReuse'] and native['sourceUnits']==916;verify(native)
    assert contract['passed'] and contract['libraryVariants']==6 and len(contract['negativeControls'])==3 and contract['zeroCycleChecks']>0
    for group in ('inputs','artifacts'):
        for name,digest in contract[group].items():assert sha(name)==digest,name
    old=json.loads((a.packet/'recipe.json').read_text(encoding='utf-8'))
    assert sha(a.packet/'recipe.json')==native['recipeSha256']==(a.packet/'recipe.sha256').read_text().strip()
    assert sha(a.packet/'replay.py')==old['replaySha256']
    assert b"if not __debug__" in (a.packet/'replay.py').read_bytes() and b"jobs must be between 1 and 2" in (a.packet/'replay.py').read_bytes()
    for name,row in old['files'].items():assert sha(a.packet/name)==row['templateSha256'],name
    key='fs/native/src-module/accel/tcg/lqemu-rational-clock.inc';source=ROOT/'engine/core/src/time.c'
    raw=(a.packet/key).read_bytes();assert b'\r\n' not in raw
    marker='\n/* Rational timeline bridge';assert raw.decode().count(marker)==1
    prefix,tail=raw.decode().split(marker,1);bridge=(marker+tail).encode();after=source.read_text(encoding='utf-8')
    before=(a.contract.parent/'before.c').read_text(encoding='utf-8')
    anchor='    uint64_t an = a->phase, ad = a->hz, bn = b->phase, bd = b->hz;\n'
    assert before.count(anchor)==1 and after==before.replace(anchor,EXTRA+anchor)
    assert sha(source)==contract['candidateSha256'] and sha(a.contract.parent/'before.c')==contract['beforeSha256']
    zero='''    /* Edge queries frequently advance a private copy by zero cycles. Preserve
     * validation, fractional phase and the full state without any division. */
    if (!cycles) return true;
'''
    assert before.count(zero)==1 and prefix.rstrip('\n')==before.replace(zero,'').rstrip('\n')
    assert prefix==contract['embeddedPrefix'] and hashlib.sha256(bridge).hexdigest()==contract['bridgeSha256']
    generated=after.encode()+bridge;digest=hashlib.sha256(generated).hexdigest()
    out=a.output;origin=out/'generated/lqemu-rational-clock.inc'
    recipe=copy.deepcopy(old);recipe['files'][key]=dict(origin=str(origin),originSha256=digest,templateSha256=digest)
    recipe['referenceProviderSha256']=native['providerSha256']
    recipe['scope']='Canonical exact-clock source: compare shortcuts plus existing zero-cycle shortcut propagated into the native prefix; native bridge, 916 unit recipes and owned resource retained; no lifecycle, licensing, fidelity or sustained-speed acceptance'
    out.mkdir(parents=True,exist_ok=False);origin.parent.mkdir();origin.write_bytes(generated)
    for name,row in recipe['files'].items():
        dest=out/name;dest.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(origin if name==key else a.packet/name,dest);assert sha(dest)==row['templateSha256']
    shutil.copy2(a.packet/'replay.py',out/'replay.py');save(out/'recipe.json',recipe);(out/'recipe.sha256').write_text(sha(out/'recipe.json')+'\n')
    save(out/'clock-compare-change.json',dict(passed=True,baselinePacket=str(a.packet),baselineRecipeSha256=sha(a.packet/'recipe.json'),
        baselineNative=str(a.native),baselineNativeSha256=sha(a.native),contract=str(a.contract),contractSha256=sha(a.contract),
        baselineProviderSha256=native['providerSha256'],recipeSha256=sha(out/'recipe.json'),changedFile=key,changedSourceFiles=1,
        sourceFiles=len(recipe['files']),unitRecipesUnchanged=recipe['units']==old['units'],sourceUnits=916,replayUnchanged=True,
        canonicalSource=str(source),canonicalSourceSha256=sha(source),oldEmbeddedPrefixSha256=hashlib.sha256(prefix.encode()).hexdigest(),
        nativeBridgeUnchanged=True,nativeBridgeSha256=hashlib.sha256(bridge).hexdigest(),nativeZeroCycleShortcutPropagated=True,
        inputs={str(Path(__file__).resolve()):sha(__file__),str(source):sha(source)},fullAuditComplete=False))
    print(json.dumps(dict(passed=True,sourceUnits=916,changedSourceFiles=1,unitRecipesUnchanged=True,output=str(out))))


if __name__=='__main__':main()
