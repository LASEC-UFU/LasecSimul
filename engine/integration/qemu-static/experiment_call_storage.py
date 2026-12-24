"""Compare private compact operation storage with the current ARM provider.
No accepted source, DLL, object or recipe is edited. No grant is changed.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shlex
import statistics
import subprocess
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT,sha,save


COMPACT='''typedef struct Call {
    Operation op;
    /* Kept outside the union: service RUN reads its budget after result. */
    uint64_t value;
    union {
        struct {
            uint32_t address,size;
            unsigned access,reg;
            bool on;
            void *buffer;
            const void *input;
            size_t length;
            uint64_t *counter;
            unsigned *bits;
            size_t *needed;
        };
        LqCpuCheckedRun run;
        LqCpuIdleResult idle;
        LqCpuIdleState idle_state;
        struct { LqClock clock; uint64_t physical_hz; };
    };
} Call;'''


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ('native','benchmark','clients','output'):parser.add_argument('--'+key,type=Path,required=True)
    args=parser.parse_args()
    for key in ('native','benchmark','clients','output'):setattr(args,key,getattr(args,key).resolve())
    out=args.output;out.mkdir(parents=True,exist_ok=False)
    native=json.loads(args.native.read_text(encoding='utf-8'));bench=json.loads((args.benchmark/'report.json').read_text(encoding='utf-8'))
    clients=json.loads(args.clients.read_text(encoding='utf-8'))
    assert native['passed'] and native['sourceUnits']==916 and not native['nativeObjectReuse'];verify(native)
    assert bench['passed'] and bench['providerSha256']==native['providerSha256'] and clients['passed'] and len(clients['runs'])==20
    inputs={str(p):sha(p) for p in (args.native,args.clients,args.benchmark/'report.json',Path(__file__).resolve(),ROOT/'engine/cpu/tcg/arm_engine.c')}
    for path,digest in json.loads((args.benchmark/'inputs.json').read_text(encoding='utf-8')).items():assert sha(path)==digest;inputs[path]=digest
    row=next(r for r in native['commands'] if any(v.endswith('/arm_engine.c') or v.endswith('\\arm_engine.c') for v in r['command']))
    source=Path(row['command'][row['command'].index('-c')+1]);original=source.read_text(encoding='utf-8')
    assert original== (ROOT/'engine/cpu/tcg/arm_engine.c').read_text(encoding='utf-8')
    start=original.index('typedef struct Call {');end=original.index('} Call;',start)+len('} Call;');old=original[start:end]
    candidate=original[:start]+COMPACT+original[end:];src=out/'arm_engine.c';src.write_bytes(candidate.encode())
    save(out/'change.json',dict(source=str(source),sourceSha256=sha(source),candidate=str(src),candidateSha256=sha(src),
        originalDeclaration=old,candidateDeclaration=COMPACT,productionChanged=False,onlyInternalStorageChanged=True))
    # A type-only probe uses the identical declarations and the native compiler.
    enum=original[original.index('typedef enum Operation {'):start]
    probe=out/'sizes.c';probe.write_bytes(('#include <stdio.h>\n#include "lqemu/cpu_checked.h"\n#include "lqemu/cpu_idle.h"\n#include "lqemu/time.h"\n'+enum+
        old.replace('} Call;','} OriginalCall;')+'\n'+COMPACT.replace('struct Call {','struct CompactCall {').replace('} Call;','} CompactCall;')+
        '\nint main(void){printf("{\\"original\\":%zu,\\"compact\\":%zu}\\n",sizeof(OriginalCall),sizeof(CompactCall));return 0;}\n').encode())
    generated={str(p):sha(p) for p in (src,probe,out/'change.json')};artifacts={};commands=[];runs=[]
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_TEST_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
    compiler=Path(native['linkCommand'][0]);env['PATH']=str(compiler.parent)+';'+env['PATH']
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    def run(name,cmd,cwd=ROOT,current=env):
        cmd=list(map(str,cmd));r=subprocess.run(cmd,cwd=cwd,env=current,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=180)
        log=out/(name+'.log');log.write_bytes(r.stdout);commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,
            log=log.name,logSha256=sha(log),environment={k:v for k,v in current.items() if k.startswith('LASECSIMUL_LQEMU_')}))
        save(out/'commands.json',commands);assert r.returncode==0,(name,r.stdout[-4000:].decode(errors='replace'));return r.stdout
    sizes_exe=out/'sizes.exe';run('build-size-probe',[compiler,'-std=gnu11','-I'+str(ROOT/'engine/cpu/include'),'-I'+str(ROOT/'engine/core/include'),probe,'-o',sizes_exe])
    sizes=json.loads(run('size-probe',[sizes_exe]));assert sizes['original']==240 and sizes['compact']<sizes['original'];save(out/'sizes.json',sizes)
    artifacts[str(sizes_exe)]=sha(sizes_exe)
    scan=list(row['dependencies']);source_tokens=[i for i,v in enumerate(scan) if Path(v).name=='arm_engine.c'];assert len(source_tokens)==1
    scan[source_tokens[0]]=str(src)
    raw=run('dependencies',scan,row['cwd']);closure=dependencies(raw,Path(row['cwd']))
    allowed={Path(p).resolve():h for group in ('sourceHashes','externalHashes') for p,h in native[group].items()};allowed[src]=sha(src)
    assert all(p in allowed and sha(p)==allowed[p] for p in closure)
    save(out/'closure.json',{str(p):sha(p) for p in closure});generated[str(out/'closure.json')]=sha(out/'closure.json')
    obj=out/'arm_engine.obj';cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(src)
    for flag,value in (('-o',obj),('-MF',out/'arm_engine.d'),('-MQ',obj)):
        if flag in cmd:cmd[cmd.index(flag)+1]=str(value)
    run('compile',cmd,row['cwd']);artifacts[str(obj)]=sha(obj)
    link=list(native['linkCommand']);index=next(i for i,v in enumerate(link) if v.startswith('@'));tokens=shlex.split(Path(link[index][1:]).read_text(encoding='utf-8'))
    assert sum(Path(t).resolve()==Path(row['output']).resolve() for t in tokens)==1
    rsp=out/'objects.rsp';rsp.write_bytes(('\n'.join(shlex.quote(str(obj) if Path(t).resolve()==Path(row['output']).resolve() else t) for t in tokens)+'\n').encode())
    link[index]='@'+str(rsp);dll=out/'compact-provider.dll';link[link.index('-o')+1]=str(dll)
    link=[('-Wl,-Map,'+str(out/'provider.map')) if v.startswith('-Wl,-Map,') else v for v in link]
    run('link',link,native['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll);generated[str(rsp)]=sha(rsp)
    for i,case in enumerate(clients['runs']):
        cmd=list(case['command']);cmd[1]=str(dll);current=dict(env);current['LASECSIMUL_LQEMU_CLOCK']=case['clock']
        for name in (cmd[0],cmd[2]):inputs[name]=sha(name)
        run('client-'+str(i),cmd,current=current)
    template=next(c['command'] for c in bench['commands'] if c['name']=='measured-0-100000');assert template[-2]=='0'
    power=subprocess.check_output(['powercfg','/getactivescheme']);save(out/'host.json',dict(powerScheme=power.decode(errors='replace'),logicalCpus=os.cpu_count(),ownerCpu=4))
    for repeat in range(14):
        for label in (('baseline','compact') if repeat%2==0 else ('compact','baseline')):
            cmd=list(template);cmd[1]=str(dll if label=='compact' else native['provider']);raw=run(str(repeat)+'-'+label,cmd)
            v=json.loads(next(s.split('=',1)[1] for s in raw.decode().splitlines() if s.startswith('checkedIrqBench=')))
            assert v['passed'] and v['interrupts']==10000 and v['affinityRestored'] and not v['profileEnabled']
            runs.append(dict(repeat=repeat,variant=label,**v));save(out/'runs.json',runs)
    assert subprocess.check_output(['powercfg','/getactivescheme'])==power
    verify(native)
    for group in (inputs,generated,artifacts):
        for path,digest in group.items():assert sha(path)==digest,path
    medians={str(block):{label:statistics.median(r['achievedFactor'] for r in runs if r['repeat']//7==block and r['variant']==label)
        for label in ('baseline','compact')} for block in (0,1)}
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,commands=commands,runs=runs,medians=medians,sizes=sizes,
        dependencyClosureVerified=True,nativeUnitsRebuilt=1,nativeUnitsReused=915,clientCases=20,irqPairs=14,productionChanged=False,
        grantsChanged=False,fullNativeRebuild=False,historicalRegressionResolved=False,globalSpeedAcceptance=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,sizes=sizes,medians=medians,output=str(out))))


if __name__=='__main__':main()
