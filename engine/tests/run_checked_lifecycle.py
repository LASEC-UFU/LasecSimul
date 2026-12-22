"""Measure native session refusal and process isolation, not product IPC.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,ctypes,hashlib,json,queue,subprocess,threading,time,uuid
from pathlib import Path
from ctypes import wintypes

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()

def main():
    if not __debug__:raise SystemExit('Lifecycle verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('client','probe','provider','descriptor','output'):p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    start=time.monotonic();runs=[]
    def execute(label,command,marker):
        before=time.monotonic();r=subprocess.run(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=35)
        (a.output/(label+'.log')).write_bytes(r.stdout)
        assert r.returncode==0 and marker in r.stdout,(label,r.returncode)
        runs.append(dict(label=label,command=command,returncode=r.returncode,wallSeconds=time.monotonic()-before,log=label+'.log'))
    probe=[str(a.probe.resolve()),str(a.provider.resolve()),str(a.descriptor.resolve())]
    client=[str(a.client.resolve()),*probe[1:]]
    execute('same-process-sequential',probe+['sequential'],b'secondCreate=-16 secondStart=skipped outputPreserved=1')
    execute('same-process-concurrent',probe+['concurrent'],b'secondCreate=0 secondStart=-16 secondClosed=1 firstIntact=1')
    for i in range(2):execute('isolated-sequential-'+str(i),client,b'guest=39 mmio=2 systick=1 idle=bounded snapshot=1 handleCleared=1')
    # Both workers publish readiness AFTER starting native runtimes, before
    # the parent releases a shared barrier. Process launch overlap is weaker.
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    kernel.CreateEventW.argtypes=[ctypes.c_void_p,wintypes.BOOL,wintypes.BOOL,wintypes.LPCWSTR];kernel.CreateEventW.restype=wintypes.HANDLE
    kernel.SetEvent.argtypes=[wintypes.HANDLE];kernel.SetEvent.restype=wintypes.BOOL
    kernel.CloseHandle.argtypes=[wintypes.HANDLE];kernel.CloseHandle.restype=wintypes.BOOL
    name='Local\\LqemuLifecycle-'+uuid.uuid4().hex;gate=kernel.CreateEventW(None,True,False,name)
    assert gate,ctypes.get_last_error()
    children=[];threads=[];outputs=[bytearray(),bytearray()];notifications=queue.Queue();commands=[];ready=set()
    def read(i,child):
        for line in iter(child.stdout.readline,b''):
            outputs[i].extend(line)
            if b'Lifecycle ready:' in line:notifications.put(i)
        child.stdout.close()
    before=time.monotonic()
    try:
        for i in range(2):
            command=probe+['concurrent',name];commands.append(command)
            child=subprocess.Popen(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT);children.append(child)
            thread=threading.Thread(target=read,args=(i,child));thread.start();threads.append(thread)
        deadline=time.monotonic()+18
        while len(ready)<2:
            assert time.monotonic()<deadline,'native readiness deadline expired'
            try:ready.add(notifications.get(timeout=.1))
            except queue.Empty:
                assert all(c.poll() is None for c in children),'worker exited before both native runtimes were ready'
        assert all(c.poll() is None for c in children)
        signaled=kernel.SetEvent(gate)
        if not signaled:raise OSError(ctypes.get_last_error(),'SetEvent failed')
        for child in children:
            status=child.wait(timeout=35)
            if status:raise RuntimeError('native worker failed: '+str(status))
    finally:
        kernel.SetEvent(gate)
        for child in children:
            if child.poll() is None:child.kill()
            child.wait()
        for thread in threads:thread.join()
        kernel.CloseHandle(gate)
        for i,output in enumerate(outputs):(a.output/('isolated-concurrent-'+str(i)+'.log')).write_bytes(output)
    for i,output in enumerate(outputs):
        assert b'mode=concurrent secondCreate=0 secondStart=-16 secondClosed=1 firstIntact=1 reusable=0' in output
        runs.append(dict(label='isolated-concurrent-'+str(i),command=commands[i],pid=children[i].pid,returncode=children[i].returncode,log='isolated-concurrent-'+str(i)+'.log'))
    report=dict(passed=True,sameProcessReusable=False,sameProcessConcurrent=False,isolatedSequential=True,isolatedConcurrentNativeActive=True,concurrentWallSeconds=time.monotonic()-before,totalWallSeconds=time.monotonic()-start,runs=runs,inputs={str(path.resolve()):sha(path) for path in (a.client,a.probe,a.provider,a.descriptor,Path(__file__))},scope='Diagnostic experiment: existing native provider and test firmware; no simulator IPC, cross-MCU causality, throughput/RSS comparison, reusable in-process contexts, unload or product multi-MCU acceptance')
    report['logHashes']={r['log']:sha(a.output/r['log']) for r in runs}
    (a.output/'report.json').write_bytes((json.dumps(report,indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,probes=len(runs),sameProcessReusable=False,isolatedConcurrentNativeActive=True)))

if __name__=='__main__':main()
