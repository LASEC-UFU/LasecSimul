"""Link checkpoint API, prefix and cost clients to the current complete Main graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import json
import re
import sys
from test_service_api import sha

BASE=Path(__file__).with_name('build_current_irq_benchmark.py')
REUSED=[]
REUSE_PATH=None
REUSE=None


def reuse_client(name,command,source,inputs,protected,reference=None,reference_path=None,visited=None):
    reference=REUSE if reference is None else reference;reference_path=REUSE_PATH if reference_path is None else reference_path
    if reference is None or name not in reference['binaries']:return None
    visited=set() if visited is None else visited
    if reference_path in visited:return None
    visited.add(reference_path)
    row=next((row for row in reference['commands'] if row['name']=='compile-'+name),None)
    if row is None:
        for file,digest in reference['protected'].items():
            if not file.endswith('report.json'):continue
            path=Path(file);assert sha(path)==digest
            parent=json.loads(path.read_text())
            if parent.get('checkpointClients'):
                result=reuse_client(name,command,source,inputs,protected,parent,path,visited)
                if result is not None:
                    protected[str(reference_path)]=sha(reference_path)
                    return result
        return None
    folder=Path(reference['binaries'][name]).parent
    previous=folder/(name+'.cpp');obj=folder/(name+'.obj')
    if previous.read_bytes()!=source.read_bytes():return None
    def normalized(values):
        result=['/Fo' if value.startswith('/Fo') else '/Fd' if value.startswith('/Fd') else value for value in values]
        result[-1]='<source>';return result
    if normalized(command)!=normalized(row['command']):return None
    log=folder/row['log'];assert sha(log)==row['logSha256']
    assert sha(obj)==reference['artifacts'][str(obj)] and sha(previous)==reference['artifacts'][str(previous)]
    for line in log.read_text(encoding='utf-8',errors='replace').splitlines():
        match=re.match(r'Note: including file:\s+(.*)',line)
        if match:
            file=Path(match[1].strip()).resolve();digest=sha(file)
            if digest!=reference['inputs'][str(file)]:return None
            inputs[str(file)]=digest
    for file in (reference_path,obj,previous,log):protected[str(file)]=sha(file)
    REUSED.append(name);return obj


if __name__=='__main__':
    aggregate='--aggregate' in sys.argv
    if aggregate:sys.argv.remove('--aggregate')
    retained='--retained' in sys.argv
    if retained:sys.argv.remove('--retained')
    live='--live' in sys.argv
    if live:sys.argv.remove('--live')
    ingress='--ingress' in sys.argv
    if ingress:sys.argv.remove('--ingress')
    frame='--frame' in sys.argv
    if frame:sys.argv.remove('--frame')
    journal='--journal' in sys.argv or frame
    if '--journal' in sys.argv:sys.argv.remove('--journal')
    if '--reuse' in sys.argv:
        index=sys.argv.index('--reuse');REUSE_PATH=Path(sys.argv[index+1]).resolve();del sys.argv[index:index+2]
        REUSE=json.loads(REUSE_PATH.read_text());assert REUSE['passed'] and REUSE['checkpointClients']
    code=BASE.read_text(encoding='utf-8')
    start=code.index("    bench=compile('benchmark'")
    end=code.index('    profiled=[]',start)
    code=code[:start]+'''    clients={}
    for name,filename in (('cost','core_checked_checkpoint_cost.cpp'),('prefix','core_checked_checkpoint_prefix.cpp'),('api','core_checked_checkpoint_api.cpp'),('code','core_checked_checkpoint_code.cpp')):
        clients[name]=compile(name,ROOT/'engine/tests'/filename)
'''+code[end:]
    if journal:
        code=code.replace("('code','core_checked_checkpoint_code.cpp')):","('code','core_checked_checkpoint_code.cpp'),('journal','core_checked_checkpoint_journal.cpp')):")
    if frame:
        code=code.replace("('journal','core_checked_checkpoint_journal.cpp')):","('journal','core_checked_checkpoint_journal.cpp'),('frame','core_checked_compact_frame.cpp')):")
    if aggregate:
        old="('code','core_checked_checkpoint_code.cpp')):";assert code.count(old)==1
        code=code.replace(old,"('code','core_checked_checkpoint_code.cpp'),('aggregate','core_checked_checkpoint_run.cpp')):")
    if retained:
        old="('code','core_checked_checkpoint_code.cpp')):";assert code.count(old)==1
        code=code.replace(old,"('code','core_checked_checkpoint_code.cpp'),('retained','core_checked_retained_block.cpp')):")
    if live:
        old="('code','core_checked_checkpoint_code.cpp')):";assert code.count(old)==1
        code=code.replace(old,"('code','core_checked_checkpoint_code.cpp'),('live','core_checked_live_block.cpp')):")
    if ingress:
        old="('code','core_checked_checkpoint_code.cpp')):";assert code.count(old)==1
        code=code.replace(old,"('code','core_checked_checkpoint_code.cpp'),('live','core_checked_live_block.cpp'),('ingress','core_checked_live_ingress.cpp')):")
    old="['/showIncludes','/I'+str(ROOT/'core/src/mcu/lqemu')]";assert code.count(old)==1
    code=code.replace(old,"['/showIncludes','/I'+str(ROOT/'core/src/mcu/lqemu'),'/I'+str(ROOT/'engine/tests')]")
    old="variants=[('benchmark',[]),('traced',[trace])]";assert code.count(old)==1
    code=code.replace(old,"variants=[(name,[]) for name in clients]")
    old='str(bench),*map(str,extra)';assert code.count(old)==1
    code=code.replace(old,'str(clients[name]),*map(str,extra)')
    old='privateTraceUnits=1,privateProfileUnits=len(profiled)';assert code.count(old)==1
    code=code.replace(old,'checkpointClients=True,privateTraceUnits=0,privateProfileUnits=len(profiled)')
    old='benchmarkUnits=1';assert code.count(old)==1
    code=code.replace(old,'benchmarkUnits='+str(6 if frame or ingress else 5 if journal or aggregate or retained or live else 4))
    old='env=vc_environment();commands=[];artifacts={}';assert code.count(old)==1
    code=code.replace(old,'inputs[str(BASE.resolve())]=sha(BASE);env=vc_environment();commands=[];artifacts={}')
    old="        text=run('compile-'+name,cmd)";assert code.count(old)==1
    code=code.replace(old,"        reused=reuse_client(name,cmd,source,inputs,protected)\n        if reused is not None:return reused\n"+old)
    old='checkpointClients=True,privateTraceUnits=0';assert code.count(old)==1
    code=code.replace(old,'checkpointClients=True,reusedClientUnits=list(REUSED),privateTraceUnits=0')
    exec(compile(code,str(BASE),'exec'),dict(__name__='__main__',__file__=__file__,BASE=BASE,reuse_client=reuse_client,REUSED=REUSED))
