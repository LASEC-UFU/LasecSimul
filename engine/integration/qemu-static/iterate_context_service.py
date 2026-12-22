"""Fast diagnostic iteration: rebuild one private unit and reuse bound native objects.
Not a clean rebuild or production promotion. Final acceptance uses the full recipe.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,shlex,shutil,subprocess,sys
from pathlib import Path
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def save(p,d):p.write_bytes((json.dumps(d,indent=2)+'\n').encode())
def main():
    if not __debug__:raise SystemExit('Context verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('baseline','output','descriptor'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();a.baseline=a.baseline.resolve();a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False)
    report=json.loads((a.baseline/'report.json').read_text());assert report['passed'] and report['sourceUnits']==916
    for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):
        for name,digest in report[group].items():assert sha(name)==digest,name
    row=next(r for r in report['commands'] if any(x.endswith('arm_runtime.c') for x in r['command']))
    own=Path(__file__).parent;original=next(Path(x) for x in row['command'] if x.endswith('arm_runtime.c'))
    source=a.output/'arm_runtime.c';source.write_bytes(original.read_bytes());shutil.copyfile(own/'arm-context-probe.inc',a.output/'arm-context-probe.inc')
    for name in ('iterate_context_service.py','test_context_service.py'):shutil.copyfile(own/name,a.output/(name+'.txt'))
    c=list(row['command']);c[c.index('-c')+1]=str(source);obj=a.output/'runtime.obj'
    for flag,value in (('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))):c[c.index(flag)+1]=value
    with (a.output/'compile.log').open('wb') as log:r=subprocess.run(c,cwd=row['cwd'],stdout=log,stderr=subprocess.STDOUT)
    assert r.returncode==0,('compile',a.output)
    dep=[];skip=False
    for token in c:
        if skip:skip=False;continue
        if token in ('-o','-MF','-MQ','-MT'):skip=True;continue
        if token in ('-c','-MD','-MMD','-MP'):continue
        dep.append(token)
    dep+=['-M','-MT','lqdeps'];r=subprocess.run(dep,cwd=row['cwd'],stdout=subprocess.PIPE,stderr=subprocess.PIPE,check=True);(a.output/'deps.log').write_bytes(r.stderr)
    allowed={Path(x).resolve() for group in ('sourceHashes','dependencyHashes','externalHashes') for x in report[group]};allowed.update([source,a.output/'arm-context-probe.inc']);closure={}
    payload=r.stdout.decode().replace('\r\n','\n').replace('\\\n',' ').split(':',1)[1]
    for name in re.findall(r'(?:\\[ \t#]|[^\s])+',payload):
        path=Path(re.sub(r'\\([ \t#])',r'\1',name).replace('$$','$'));path=path.resolve() if path.is_absolute() else (Path(row['cwd'])/path).resolve()
        assert path in allowed,path;closure[str(path)]=sha(path)
    link=list(report['linkCommand']);rsp_index=next(i for i,x in enumerate(link) if x.startswith('@'));old_rsp=Path(link[rsp_index][1:]);objects=shlex.split(old_rsp.read_text());assert objects.count(row['output'])==1
    objects=[str(obj) if x==row['output'] else x for x in objects];rsp=a.output/'objects.rsp';rsp.write_text('\n'.join(shlex.quote(x) for x in objects)+'\n')
    link[rsp_index]='@'+str(rsp);dll=a.output/'probe.dll';link[link.index('-o')+1]=str(dll)
    link=[('-Wl,-Map,'+str(a.output/'provider.map')) if x.startswith('-Wl,-Map,') else x for x in link]
    with (a.output/'link.log').open('wb') as log:r=subprocess.run(link,cwd=row['cwd'],stdout=log,stderr=subprocess.STDOUT)
    assert r.returncode==0,('link',a.output)
    cases=[]
    for control,expected,marker in [(0,0,b'CONTEXT_RESULT cpus=2 instructions=8'),(1,32,b'CONTEXT_REFUSAL'),(2,35,b'CONTEXT_MISMATCH RAM'),(3,31,b'CONTEXT_REALIZE index=1 status=-16')]:
        command=[sys.executable,str(own/'test_context_service.py'),'--worker','--provider',str(dll),'--descriptor',str(a.descriptor.resolve()),'--control',str(control)]
        r=subprocess.run(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=30);log=a.output/('control-%d.log'%control);log.write_bytes(r.stdout)
        cases.append(dict(control=control,command=command,returncode=r.returncode,expected=expected,passed=r.returncode==expected and marker in r.stdout,log=log.name,logSha256=sha(log)))
    for name,digest in closure.items():assert sha(name)==digest,name
    for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):
        for name,digest in report[group].items():assert sha(name)==digest,name
    result=dict(passed=all(x['passed'] for x in cases),diagnostic=True,nativeObjectReuse=True,baselineReport=str(a.baseline/'report.json'),baselineReportSha256=sha(a.baseline/'report.json'),sourceDependencies=closure,compileCommand=c,linkCommand=link,provider=str(dll),providerSha256=sha(dll),objectSha256=sha(obj),descriptorSha256=sha(a.descriptor),cases=cases,scope=__doc__)
    save(a.output/'report.json',result);print(json.dumps(dict(passed=result['passed'],cases=[(x['control'],x['returncode'],x['passed']) for x in cases],output=str(a.output))))
if __name__=='__main__':main()
