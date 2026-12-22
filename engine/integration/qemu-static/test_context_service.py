"""Build and test two private ARM instances in one initialized native service.
Leaves service teardown explicitly unproven; every worker exits without unload.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,ctypes,hashlib,json,os,shutil,subprocess,sys,time
from pathlib import Path

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def save(p,d):p.write_bytes((json.dumps(d,indent=2)+'\n').encode())

def worker(a):
    # No restart or DLL unload is claimed. The child process owns the retained
    # native service, CPU fibers, I/O/RCU threads and all borrowed backing.
    dll=ctypes.CDLL(str(a.provider.resolve()));function=dll.lq_tcg_context_probe
    function.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_uint];function.restype=ctypes.c_int
    raw=a.descriptor.read_bytes();image=ctypes.create_string_buffer(raw)
    result=function(image,len(raw),a.control)
    print('CONTEXT_WORKER return='+str(result),flush=True);os._exit(0 if result==0 else 40)

def main():
    if not __debug__:raise SystemExit('Context verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--worker',action='store_true')
    for name in ('packet','output','provider','descriptor'):parser.add_argument('--'+name,type=Path)
    parser.add_argument('--control',type=int,default=0);parser.add_argument('--jobs',type=int,default=16)
    a=parser.parse_args()
    if a.worker:return worker(a)
    assert a.packet and a.output and a.descriptor and 1<=a.jobs<=32
    baseline=a.packet.resolve();a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False)
    recipe=json.loads((baseline/'recipe.json').read_text());assert sha(baseline/'recipe.json')==(baseline/'recipe.sha256').read_text().strip()
    assert sha(baseline/'replay.py')==recipe['replaySha256']
    for name,entry in recipe['files'].items():assert sha(baseline/name)==entry['templateSha256'],name
    before={str(baseline/name):sha(baseline/name) for name in recipe['files']}
    before[str(baseline/'recipe.json')]=sha(baseline/'recipe.json');before[str(baseline/'replay.py')]=sha(baseline/'replay.py')
    packet=a.output/'packet';shutil.copytree(baseline,packet)
    snapshots=a.output/'own-sources';snapshots.mkdir()
    for name in ('arm-context-probe.inc','test_context_service.py'):
        shutil.copyfile(Path(__file__).parent/name,snapshots/(name+'.txt'))
    changes=[]
    def edit(name,anchor,replacement):
        path=packet/name;raw=path.read_bytes();assert raw.count(anchor)==1,(name,anchor)
        path.write_bytes(raw.replace(anchor,replacement));recipe['files'][name]['templateSha256']=sha(path)
        changes.append(dict(file=name,originalTemplateSha256=hashlib.sha256(raw).hexdigest(),newTemplateSha256=sha(path),anchor=anchor.decode(),replacement=replacement.decode()))
    prefix='fs/project/engine/cpu/tcg/'
    edit(prefix+'arm_core.c',b'static bool core_runtime_used;',b'extern bool lq_context_probe_admit(const LqTcgArmCoreConfig *);\nstatic bool core_runtime_used;')
    edit(prefix+'arm_core.c',b'first_cpu || core_runtime_used || lq_tcg_runtime_closing()',b'((first_cpu || core_runtime_used) && !lq_context_probe_admit(cfg)) || lq_tcg_runtime_closing()')
    edit(prefix+'arm_runtime.c',b'#define REQUEST_CLOSED',b'static bool lq_context_probe_active(void);\nstatic int lq_context_probe_exec(CPUState *);\n#define REQUEST_CLOSED')
    edit(prefix+'arm_runtime.c',b'    LqTcgArmRuntime *r=active_runtime;\n    if(!r)return tcg_cpu_exec(cpu);',b'    if(lq_context_probe_active())return lq_context_probe_exec(cpu);\n    LqTcgArmRuntime *r=active_runtime;\n    if(!r)return tcg_cpu_exec(cpu);')
    path=packet/(prefix+'arm_runtime.c');previous=sha(path);path.write_bytes(path.read_bytes()+b'\n#include "arm-context-probe.inc"\n');recipe['files'][prefix+'arm_runtime.c']['templateSha256']=sha(path)
    changes.append(dict(file=prefix+'arm_runtime.c',originalTemplateSha256=previous,newTemplateSha256=sha(path),append='#include "arm-context-probe.inc"'))
    original=Path(__file__).parent/'arm-context-probe.inc';target=packet/(prefix+original.name);shutil.copyfile(original,target)
    recipe['files'][prefix+original.name]=dict(origin=str(original),originSha256=sha(original),templateSha256=sha(target))
    recipe['scope']='Private R01 two-context experiment; baseline gates replaced by bounded service admission; no production promotion, session teardown, restart, hardware or performance acceptance.'
    save(packet/'recipe.json',recipe);(packet/'recipe.sha256').write_text(sha(packet/'recipe.json')+'\n')
    save(a.output/'experiment.json',dict(baselineRecipeSha256=sha(baseline/'recipe.json'),experimentRecipeSha256=sha(packet/'recipe.json'),changes=changes,inputs={str(a.descriptor.resolve()):sha(a.descriptor),str(original):sha(original),str(Path(__file__).resolve()):sha(__file__)},scope=recipe['scope']))
    command=[sys.executable,str(packet/'replay.py'),'build','--packet',str(packet),'--output',str(a.output/'build'),'--jobs',str(a.jobs)]
    begin=time.monotonic()
    with (a.output/'build-driver.log').open('wb') as log:r=subprocess.run(command,stdout=log,stderr=subprocess.STDOUT)
    assert r.returncode==0,('build failed',a.output/'build-driver.log')
    native=json.loads((a.output/'build/report.json').read_text());assert native['passed'] and native['sourceUnits']==916 and not native['nativeObjectReuse']
    cases=[]
    for control,expected,marker in [(0,0,b'CONTEXT_RESULT cpus=2 instructions=8'),(1,32,b'CONTEXT_REFUSAL'),(2,35,b'CONTEXT_MISMATCH RAM'),(3,31,b'CONTEXT_REALIZE index=1 status=-16')]:
        cmd=[sys.executable,str(Path(__file__).resolve()),'--worker','--provider',native['provider'],'--descriptor',str(a.descriptor.resolve()),'--control',str(control)]
        r=subprocess.run(cmd,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=30)
        log=a.output/('control-%d.log'%control);log.write_bytes(r.stdout)
        row=dict(control=control,command=cmd,returncode=r.returncode,expected=expected,passed=r.returncode==expected and marker in r.stdout,log=log.name,logSha256=sha(log));cases.append(row);save(a.output/'cases.json',cases)
        if control==0:
            row['passed']=row['passed'] and all(x in r.stdout for x in (b'CONTEXT_FOREIGN select=-1 read=-1 outputPreserved=1',b'CONTEXT_CLOSE status=-95 phase=closing peerInstructions=1 peerR0=19 peerCycles=5'))
            save(a.output/'cases.json',cases)
        assert row['passed'],row
    for path,digest in before.items():assert sha(path)==digest,path
    report=dict(passed=True,sourceUnits=916,nativeObjectReuse=False,provider=native['provider'],providerSha256=native['providerSha256'],nativeReportSha256=sha(a.output/'build/report.json'),experimentSha256=sha(a.output/'experiment.json'),cases=cases,wallSeconds=time.monotonic()-begin,serviceRetained=True,teardownProven=False,baselineUnchanged=True,scope=recipe['scope'])
    save(a.output/'report.json',report);print(json.dumps(dict(passed=True,cases=len(cases),serviceRetained=True,teardownProven=False)))

if __name__=='__main__':main()
