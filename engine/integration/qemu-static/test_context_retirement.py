"""Private R01 AS retirement, peer execution and terminal group disposal.
Diagnostic mode reuses bound objects; --full rebuilds all 916 units.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,shlex,shutil,subprocess,sys,time
from pathlib import Path
OWN=Path(__file__).resolve().parent
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def save(p,d):p.write_bytes((json.dumps(d,indent=2)+'\n').encode())
def replace(text,old,new):
    assert text.count(old)==1,old
    return text.replace(old,new)
def overrides(root):
    project=root/'source/project/engine/cpu/tcg';result={}
    header=(OWN/'arm-context-retire-api.h').read_text()
    result['arm-context-retire-api.h']=header
    text=(project/'arm_core.c').read_text()
    text=replace(text,'static bool core_runtime_used;','#include "arm-context-retire-api.h"\nstatic bool core_runtime_used;')
    text=replace(text,'if (first_cpu != cpu || CPU_NEXT(cpu) || qdev_is_realized','if (((first_cpu != cpu || CPU_NEXT(cpu)) && !lq_context_group_terminal(cpu)) || qdev_is_realized')
    text=replace(text,'g_assert(!first_cpu && !qdev_is_realized(DEVICE(cpu)) && !cpu->tb_jmp_cache);','g_assert((!first_cpu || lq_context_group_terminal(NULL)) && !qdev_is_realized(DEVICE(cpu)) && !cpu->tb_jmp_cache);')
    text=replace(text,'    core->system.cpu = NULL;','    if(lq_context_group_terminal(cpu)) {\n        int split=lq_context_group_split_threads(cpu);if(split)return split;\n    }\n    core->system.cpu = NULL;')
    result['arm_core.c']=text
    text=(project/'arm_instance.c').read_text()
    result['arm_instance.c']=text+'\n#include "arm-context-retire-api.h"\nbool lq_context_group_maps_ready(void *opaque)\n{\n    LqTcgArmInstance *instance=opaque;\n    return instance && instance->phase==LQ_ARM_INSTANCE_OWNER_CLOSED && lq_tcg_arm_map_reclaimed(&instance->map_retirement);\n}\n'
    for name,function in [('arm_address_space.inc','lq_context_group_as'),('arm_retire_tcg.inc','lq_context_group_terminal')]:
        text=(project/name).read_text();text='#include "arm-context-retire-api.h"\n'+text
        text=replace(text,'first_cpu != cpu || CPU_NEXT(cpu)','((first_cpu != cpu || CPU_NEXT(cpu)) && !'+function+'(cpu))')
        result[name]=text
    result['arm_runtime.c']=(project/'arm_runtime.c').read_text()
    text=(project/'arm-context-probe.inc').read_text()
    prefix='''#include "arm-context-retire-api.h"
static struct {
    QemuSemaphore cleanup_ready,shutdown_request,shutdown_ready;
    bool returned,converted;
    unsigned closed_mask,thread_splits;
    int shutdown_status;
    uint64_t code_bytes,context_bytes;
} retire_state;
static void *context_retire_io(void *);
static int context_retire_finish(void);
'''
    text=replace(text,'uint8_t rom[2][4096],ram[2][4096];','uint8_t *rom[2],*ram[2];')
    text=replace(text,'qemu_sem_wait(&s->finish);','qemu_sem_wait(&s->finish);return context_retire_io(s);')
    text=replace(text,'lqemu_inproc_vcpu_main(lqemu_inproc_vcpu_arg());abort();','lqemu_inproc_vcpu_main(lqemu_inproc_vcpu_arg());retire_state.returned=true;\n    SwitchToFiber(context_probe.host_fiber);abort();')
    text=replace(text,'control>3','control>6')
    text=replace(text,'s->host_fiber=IsThreadAFiber()?','retire_state.converted=!IsThreadAFiber();\n    s->host_fiber=IsThreadAFiber()?')
    text=replace(text,'qemu_sem_init(&s->ready,0);','qemu_sem_init(&retire_state.cleanup_ready,0);qemu_sem_init(&retire_state.shutdown_request,0);qemu_sem_init(&retire_state.shutdown_ready,0);\n    qemu_sem_init(&s->ready,0);')
    text=replace(text,'        /* Identical guest addresses,','        s->rom[i]=VirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);\n        s->ram[i]=VirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);\n        g_assert(s->rom[i] && s->ram[i]);\n        /* Identical guest addresses,')
    begin=text.index('    /* Measure the existing singleton AS-retirement barrier.')
    text=text[:begin]+'    return context_retire_finish();\n}\n'
    text=text.replace('serviceRetained=1 teardown=unproven','retirement=pending')
    result['arm-context-probe.inc']=prefix+text+'\n'+(OWN/'arm-context-retire.inc').read_text()
    return result
def verify(report):
    for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):
        for path,digest in report[group].items():assert sha(path)==digest,path
    assert sha(report['provider'])==report['providerSha256']
def run_cases(output,provider,descriptor,repeat):
    cases=[]
    plan=[(0,0,b'RETIRE_RESULT'),(1,32,b'CONTEXT_REFUSAL'),(2,35,b'CONTEXT_MISMATCH RAM'),(3,31,b'CONTEXT_REALIZE index=1 status=-16'),(4,51,b'RETIRE_REFUSED stage=as cpu=0'),(5,0,b'RETIRE_PIN blocked=1'),(6,54,b'RETIRE_REFUSED stage=thread-aliases before-finalize=1')]
    plan+=[(control,0,b'RETIRE_RESULT') for _ in range(repeat) for control in (0,5)]
    for index,(control,expected,marker) in enumerate(plan):
        command=[sys.executable,str(OWN/'test_context_service.py'),'--worker','--provider',str(provider),'--descriptor',str(descriptor.resolve()),'--control',str(control)]
        try:r=subprocess.run(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=30);raw=r.stdout;code=r.returncode
        except subprocess.TimeoutExpired as error:raw=error.stdout or b'';code=-999
        log=output/(('control-%d.log'%control) if index<7 else ('repeat-%03d-mode-%d.log'%(index-7,control)));log.write_bytes(raw)
        passed=code==expected and marker in raw
        if control==4:passed=passed and b'symbolic=ENOTSUP' in raw
        if control in (0,5):passed=passed and b'RETIRE_PEER cpu=1 instructions=1 r0=19 cycles=5' in raw and b'RETIRE_RESULT contexts=2 handlesCleared=1 graphs=0 cpus=0 threadSplits=1 backingFreed=4 ownerExited=1 ioJoined=1 rcuJoined=1 tcgReleased=1 restart=unproven' in raw
        cases.append(dict(control=control,command=command,returncode=code,expected=expected,passed=passed,log=log.name,logSha256=sha(log)));save(output/'cases.json',cases)
    return cases
def main():
    if not __debug__:raise SystemExit('Context verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('baseline','output','descriptor'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--full',action='store_true');parser.add_argument('--jobs',type=int,default=16);parser.add_argument('--repeat',type=int,default=10);a=parser.parse_args()
    assert 0<=a.repeat<=100 and 1<=a.jobs<=32
    a.baseline=a.baseline.resolve();a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False)
    report=json.loads((a.baseline/'build/report.json').read_text());assert report['passed'] and report['sourceUnits']==916;verify(report)
    changes=overrides(a.baseline/'build');inputs=a.output/'inputs';inputs.mkdir()
    for name,text in changes.items():(inputs/name).write_bytes(text.encode())
    for name in ('test_context_retirement.py','arm-context-retire.inc','arm-context-retire-api.h','test_context_service.py'):shutil.copyfile(OWN/name,a.output/(name+'.txt'))
    epoch=dict(baselineReport=str(a.baseline/'build/report.json'),baselineReportSha256=sha(a.baseline/'build/report.json'),full=a.full,inputs={str(p):sha(p) for p in inputs.iterdir()},ownInputs={str(OWN/name):sha(OWN/name) for name in ('test_context_retirement.py','arm-context-retire.inc','arm-context-retire-api.h','test_context_service.py')},descriptor=str(a.descriptor.resolve()),descriptorSha256=sha(a.descriptor),scope=__doc__)
    save(a.output/'epoch.json',epoch);begin=time.monotonic();commands=[]
    if a.full:
        packet=a.output/'packet';shutil.copytree(a.baseline/'packet',packet);recipe=json.loads((packet/'recipe.json').read_text())
        for name in changes:
            relative='fs/project/engine/cpu/tcg/'+name;old=recipe['files'].get(relative,{});shutil.copyfile(inputs/name,packet/relative)
            recipe['files'][relative]=dict(origin=str(inputs/name),originSha256=sha(inputs/name),templateSha256=sha(packet/relative),previousTemplateSha256=old.get('templateSha256'))
        recipe['scope']='Private R01 terminal group retirement. Individual AS/map closure and peer execution, then permanent owner exit and group disposal. No reusable service, unload or production promotion.'
        save(packet/'recipe.json',recipe);(packet/'recipe.sha256').write_text(sha(packet/'recipe.json')+'\n')
        cmd=[sys.executable,str(packet/'replay.py'),'build','--packet',str(packet),'--output',str(a.output/'build'),'--jobs',str(a.jobs)]
        with (a.output/'build-driver.log').open('wb') as log:r=subprocess.run(cmd,stdout=log,stderr=subprocess.STDOUT)
        assert r.returncode==0,'full build';native=json.loads((a.output/'build/report.json').read_text());verify(native);provider=Path(native['provider']);commands=[cmd]
    else:
        replacements={};allowed={Path(p).resolve() for group in ('sourceHashes','dependencyHashes','externalHashes') for p in report[group]};allowed.update(p.resolve() for p in inputs.iterdir());closure={}
        for i,row in enumerate(report['commands']):
            source=next((Path(x) for x in row['command'] if x.endswith('.c')),None)
            if source is None:continue
            source=source.resolve() if source.is_absolute() else (Path(row['cwd'])/source).resolve()
            if source.name not in ('arm_core.c','arm_instance.c','arm_runtime.c','physmem-composed.c','tb-composed.c'):continue
            if source.name.endswith('-composed.c'):
                text=source.read_text();name='arm_address_space.inc' if source.name.startswith('physmem') else 'arm_retire_tcg.inc'
                text,n=re.subn(r'#include "[^"]*'+re.escape(name)+r'"',lambda _:'#include "'+(inputs/name).as_posix()+'"',text);assert n==1
                (inputs/source.name).write_bytes(text.encode());allowed.add((inputs/source.name).resolve())
            c=list(row['command']);c[c.index('-c')+1]=str(inputs/source.name);obj=a.output/('unit-%04d.obj'%i)
            for flag,value in (('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))):c[c.index(flag)+1]=value
            dep=[];skip=False
            for token in c:
                if skip:skip=False;continue
                if token in ('-o','-MF','-MQ','-MT'):skip=True;continue
                if token in ('-c','-MD','-MMD','-MP'):continue
                dep.append(token)
            dep+=['-M','-MT','lqdeps'];r=subprocess.run(dep,cwd=row['cwd'],stdout=subprocess.PIPE,stderr=subprocess.PIPE,check=True);(a.output/('deps-%04d.log'%i)).write_bytes(r.stderr)
            payload=r.stdout.decode().replace('\r\n','\n').replace('\\\n',' ').split(':',1)[1]
            for name in re.findall(r'(?:\\[ \t#]|[^\s])+',payload):
                path=Path(re.sub(r'\\([ \t#])',r'\1',name).replace('$$','$'));path=path.resolve() if path.is_absolute() else (Path(row['cwd'])/path).resolve();assert path in allowed,path;closure[str(path)]=sha(path)
            with (a.output/('compile-%04d.log'%i)).open('wb') as log:r=subprocess.run(c,cwd=row['cwd'],stdout=log,stderr=subprocess.STDOUT)
            assert r.returncode==0,('compile',i);replacements[row['output']]=str(obj);commands.append(c)
        assert len(replacements)==5,replacements
        link=list(report['linkCommand']);index=next(i for i,x in enumerate(link) if x.startswith('@'));old=shlex.split(Path(link[index][1:]).read_text());assert all(old.count(x)==1 for x in replacements)
        rsp=a.output/'objects.rsp';rsp.write_text('\n'.join(shlex.quote(replacements.get(x,x)) for x in old)+'\n');link[index]='@'+str(rsp);provider=a.output/'probe.dll';link[link.index('-o')+1]=str(provider)
        link=[('-Wl,-Map,'+str(a.output/'provider.map')) if x.startswith('-Wl,-Map,') else x for x in link]
        with (a.output/'link.log').open('wb') as log:r=subprocess.run(link,cwd=report['commands'][0]['cwd'],stdout=log,stderr=subprocess.STDOUT)
        assert r.returncode==0,'link';commands.append(link)
        save(a.output/'diagnostic.json',dict(nativeObjectReuse=True,sourceDependencies=closure,replacements=replacements,objectHashes={p:sha(p) for p in replacements.values()},commands=commands))
    cases=run_cases(a.output,provider,a.descriptor,a.repeat);verify(report)
    result=dict(passed=all(x['passed'] for x in cases),full=a.full,nativeObjectReuse=not a.full,sourceUnits=916 if a.full else 5,provider=str(provider),providerSha256=sha(provider),epochSha256=sha(a.output/'epoch.json'),cases=cases,wallSeconds=time.monotonic()-begin,scope='Experimental terminal group retirement; restart, service reuse, unload, full Core and hardware/timing/performance acceptance remain unproven.')
    save(a.output/'report.json',result);print(json.dumps(dict(passed=result['passed'],full=a.full,cases=[(x['control'],x['returncode'],x['passed']) for x in cases],output=str(a.output))))
if __name__=='__main__':main()
