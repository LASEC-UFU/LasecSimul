"""Check rational-clock ordering against independent exact integer arithmetic.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import random
import shutil
import subprocess
from test_service_api import ROOT,sha,save,vc_environment


class Clock(ctypes.Structure):
    _fields_=[('now_ps',ctypes.c_int64),('hz',ctypes.c_uint64),('phase',ctypes.c_uint64),('period_num',ctypes.c_uint64)]


LIMIT=(1<<63)-1
MAXIMUM=10**15
def valid(c):
    return c is not None and 0<=c[0]<LIMIT and 0<c[1]<=c[3]<=MAXIMUM and c[2]<c[1]


def expected(a,b):
    if not valid(a) or not valid(b):return 0
    left=a[0]*a[1]+a[2];right=b[0]*b[1]+b[2]
    # Python integers do not overflow; compare complete rational instants.
    left*=b[1];right*=a[1]
    return (left>right)-(left<right)


def cases():
    randomizer=random.Random(0x20261224)
    rates=(1,3,7,12000000,16000000,72000000,168000000,240000000,10**12,MAXIMUM)
    def clock(now,hz=None,phase=None):
        if hz is None:hz=randomizer.choice(rates)
        return (now,hz,randomizer.randrange(hz) if phase is None else phase,randomizer.randint(hz,MAXIMUM))
    for i in range(50000):
        now=randomizer.choice((0,1,LIMIT-1,randomizer.randrange(LIMIT)))
        hz=randomizer.choice(rates) if i%2 else randomizer.randint(1,MAXIMUM)
        yield 'equal-denominator',clock(now,hz),clock(now,hz)
        a,b=randomizer.sample(rates,2);phase=randomizer.randrange(b)
        yield 'zero-phase',clock(now,a,0),clock(now,b,phase)
        a,b=randomizer.sample(rates[1:],2)
        yield 'fractional',clock(now,a,randomizer.randrange(1,a)),clock(now,b,randomizer.randrange(1,b))
        a,b=randomizer.sample(range(3),2)
        yield 'different-integer',clock(a),clock(b)
    # Close fractions, equivalent fractions with different denominators, and
    # the reserved timestamp exercise cases invisible at float precision.
    for now in (0,1,123456789000,LIMIT-2,LIMIT-1):
        for denominator in rates:
            for phase in {0,denominator//2,denominator-1}:
                c=(now,denominator,phase,MAXIMUM)
                for other in {0,phase,min(phase+1,denominator-1),denominator-1}:
                    yield 'boundary',c,(now,denominator,other,denominator)
        yield 'equivalent',(now,3,1,3),(now,6,2,7)
        yield 'close-fraction',(now,MAXIMUM,MAXIMUM-1,MAXIMUM),(now,MAXIMUM-1,MAXIMUM-2,MAXIMUM)
    good=(0,16,1,1000)
    for bad in ((-1,16,1,1000),(LIMIT,16,1,1000),(0,0,0,1000),(0,16,16,1000),(0,16,1,15),(0,16,1,MAXIMUM+1),
                (0,1,0,0),(0,0,7,0),(0,1,0,(1<<64)-1),(0,(1<<64)-1,0,(1<<64)-1)):
        yield 'invalid',bad,good;yield 'invalid',good,bad;yield 'invalid',bad,(bad[0],bad[1],0,bad[3])
    yield 'null',None,good;yield 'null',good,None;yield 'null',None,None


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('output','native-packet'):p.add_argument('--'+key,type=Path,required=True)
    p.add_argument('--baseline-ref',default='7f1ee6ff75434bc961c7ce8d7ec75a99f97e5110')
    a=p.parse_args();baseline_ref=a.baseline_ref;out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    current=ROOT/'engine/core/src/time.c';header=ROOT/'engine/core/include/lqemu/time.h'
    old=subprocess.check_output(['git','show',baseline_ref+':engine/core/src/time.c'],cwd=ROOT)
    before=out/'before.c';before.write_bytes(old);candidate=current.read_bytes();assert old!=candidate
    inputs={str(f):sha(f) for f in (current,header,Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py')}
    recipe=json.loads((a.native_packet/'recipe.json').read_text(encoding='utf-8'))
    key='fs/native/src-module/accel/tcg/lqemu-rational-clock.inc';native_inc=a.native_packet/key
    assert sha(native_inc)==recipe['files'][key]['templateSha256']
    native_text=native_inc.read_text(encoding='utf-8');marker='\n/* Rational timeline bridge';assert native_text.count(marker)==1
    prefix,bridge=native_text.split(marker,1);embedded=out/'embedded-before.c';embedded.write_bytes((prefix+'\n').encode())
    frozen_header=a.native_packet/'fs/native/src-module/include/lqemu/time.h'
    assert header.read_text(encoding='utf-8')==frozen_header.read_text(encoding='utf-8')
    for f in (native_inc,frozen_header,a.native_packet/'recipe.json'):inputs[str(f.resolve())]=sha(f)
    env=dict(os.environ);gcc=Path('C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe');env['PATH']=str(gcc.parent)+';'+env['PATH'];msvc=vc_environment();cl=shutil.which('cl',path=msvc['PATH']);assert cl
    inputs[str(gcc)]=sha(gcc);inputs[cl]=sha(cl);commands=[];libraries={};artifacts={}
    def run(name,cmd,environment):
        r=subprocess.run(list(map(str,cmd)),cwd=ROOT,env=environment,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=120)
        log=out/(name+'.log');log.write_bytes(r.stdout);commands.append(dict(name=name,command=list(map(str,cmd)),returncode=r.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);assert r.returncode==0,(name,r.stdout.decode(errors='replace'))
    for compiler in ('gcc','msvc'):
        for label,source in (('before',before),('embedded-before',embedded),('candidate',current)):
            name=compiler+'-'+label;dll=out/(name+'.dll')
            if compiler=='gcc':run(name,[gcc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-shared','-I'+str(header.parents[1]),source,'-o',dll],env)
            else:
                definition=out/(name+'.def');definition.write_text('EXPORTS\n lq_clock_compare\n lq_clock_advance\n lq_clock_edge\n')
                run(name,[cl,'/nologo','/std:c11','/W4','/WX','/O2','/LD','/I'+str(header.parents[1]),source,'/Fo'+str(out/(name+'.obj')),
                    '/link','/DEF:'+str(definition),'/OUT:'+str(dll)],msvc)
            artifacts[str(dll)]=sha(dll);library=ctypes.CDLL(str(dll));fn=library.lq_clock_compare
            fn.argtypes=[ctypes.POINTER(Clock),ctypes.POINTER(Clock)];fn.restype=ctypes.c_int
            advance=library.lq_clock_advance;advance.argtypes=[ctypes.POINTER(Clock),ctypes.c_uint64];advance.restype=ctypes.c_bool
            edge=library.lq_clock_edge;edge.argtypes=[ctypes.POINTER(Clock),ctypes.c_uint64,ctypes.POINTER(ctypes.c_int64)];edge.restype=ctypes.c_bool
            libraries[name]=(library,fn,advance,edge)
    counts={};total=0;zero_checks=0
    for category,a,b in cases():
        ca=Clock(*a) if a is not None else None;cb=Clock(*b) if b is not None else None
        raw_a=bytes(ca) if ca is not None else None;raw_b=bytes(cb) if cb is not None else None;answer=expected(a,b)
        for name,(_,fn,advance,edge) in libraries.items():
            actual=fn(ctypes.byref(ca) if ca is not None else None,ctypes.byref(cb) if cb is not None else None)
            assert actual==answer,(category,name,a,b,actual,answer)
            assert (bytes(ca) if ca is not None else None)==raw_a and (bytes(cb) if cb is not None else None)==raw_b
            if category in ('boundary','invalid','null','equivalent','close-fraction') or total%67==0:
                for clock,values,original in ((ca,a,raw_a),(cb,b,raw_b)):
                    pointer=ctypes.byref(clock) if clock is not None else None
                    assert advance(pointer,0)==valid(values),(name,values)
                    value=ctypes.c_int64(-123);ok=valid(values) and not (values[0]==LIMIT-1 and values[2]!=0)
                    assert edge(pointer,0,ctypes.byref(value))==ok
                    assert value.value==(values[0]+(values[2]!=0) if ok else -123)
                    assert (bytes(clock) if clock is not None else None)==original
                    zero_checks+=1
        counts[category]=counts.get(category,0)+1;total+=1
    # Three wrong candidates check the independent oracle's sensitivity.
    text=candidate.decode();same='if (a->hz == b->hz) return (a->phase > b->phase) - (a->phase < b->phase);'
    zero='if (!a->phase || !b->phase) return (a->phase != 0) - (b->phase != 0);'
    mutations={'ignore-equal-phase':text.replace(same,'if (a->hz == b->hz) return 0;'),
        'ignore-other-fraction':text.replace(zero,'if (!a->phase || !b->phase) return 0;'),
        'skip-validation':text.replace('if (!valid(a) || !valid(b)) return 0;','if (!a || !b) return 0;')}
    negative=[]
    for name,text in mutations.items():
        src=out/(name+'.c');src.write_bytes(text.encode());dll=out/(name+'.dll');run(name,[gcc,'-std=c11','-O2','-shared','-I'+str(header.parents[1]),src,'-o',dll],env)
        library=ctypes.CDLL(str(dll));fn=library.lq_clock_compare;fn.argtypes=[ctypes.POINTER(Clock),ctypes.POINTER(Clock)];fn.restype=ctypes.c_int
        witness=None
        for category,a,b in cases():
            ca=Clock(*a) if a is not None else None;cb=Clock(*b) if b is not None else None
            actual=fn(ctypes.byref(ca) if ca is not None else None,ctypes.byref(cb) if cb is not None else None);answer=expected(a,b)
            if actual!=answer:witness=dict(category=category,a=a,b=b,actual=actual,expected=answer);break
        assert witness,name;negative.append(dict(name=name,witness=witness,sourceSha256=sha(src),dllSha256=sha(dll)))
    for group in (inputs,artifacts):
        for path,digest in group.items():assert sha(path)==digest,path
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,cases=total,categories=counts,libraryVariants=6,
        comparisons=total*6,zeroCycleChecks=zero_checks,embeddedBeforeSha256=sha(embedded),embeddedPrefix=prefix,bridgeSha256=hashlib.sha256((marker+bridge).encode()).hexdigest(),
        oracle='Python arbitrary-precision cross multiplication of complete rational instants',inputsUnchanged=True,
        negativeControls=negative,beforeSha256=sha(before),candidateSha256=sha(current),baselineRef=baseline_ref,siliconCyclesProved=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,cases=total,comparisons=total*6,zeroCycleChecks=zero_checks,categories=counts,negativeControls=len(negative))))


if __name__=='__main__':main()
