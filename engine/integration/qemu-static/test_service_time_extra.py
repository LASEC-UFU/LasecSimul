"""Public fractional service timeline, old-provider compatibility and lifecycle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess,sys,xml.etree.ElementTree as ET
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment
from test_context_retirement import verify

def main():
    if not __debug__:raise SystemExit('Service time verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('final','baseline','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False)
    native=json.loads((a.final/'build/report.json').read_text());verify(native);provider=Path(native['provider'])
    old=json.loads((a.baseline/'report.json').read_text());assert old['passed'] and sha(old['provider'])==old['providerSha256']
    names=['engine/tools/compile_chip.py','engine/tests/cpu_service_time_client.c','engine/tests/run_checked_lifecycle.py','engine/integration/qemu-static/test_service_time_extra.py']
    names+=['engine/chips/'+n for n in ('cortex-m4f.xml','stm32.xml','stm32f4.xml','stm32f405.xml')]
    names+=['engine/cpu/include/lqemu/'+n for n in ('cpu_service_time.h','cpu_service.h','cpu_clock.h','cpu_checked.h','cpu.h')]
    inputs={str(ROOT/n):sha(ROOT/n) for n in names};generated=a.output/'profile';generated.mkdir();runs=[]
    for name in ('cortex-m4f.xml','stm32.xml','stm32f4.xml','stm32f405.xml'):
        tree=ET.fromstring((ROOT/'engine/chips'/name).read_bytes())
        if name=='cortex-m4f.xml':tree.find('cpu').set('reset-hz','12000000')
        ET.ElementTree(tree).write(generated/name,encoding='utf8',xml_declaration=True)
    def execute(label,command,env,marker,timeout=60):
        r=subprocess.run(command,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout);log=a.output/(label+'.log');log.write_bytes(r.stdout)
        row=dict(label=label,command=command,returncode=r.returncode,log=log.name,logSha256=sha(log),passed=r.returncode==0 and marker in r.stdout)
        runs.append(row);save(a.output/'runs.json',runs);assert row['passed'],label
    descriptor=generated/'fractional.lqchip'
    execute('descriptor',[sys.executable,str(ROOT/'engine/tools/compile_chip.py'),str(generated/'stm32f405.xml'),'--format','3','--output',str(descriptor)],dict(os.environ),b'')
    msvc=vc_environment();executables={}
    for compiler in ('gcc','msvc'):
        directory=a.output/compiler;directory.mkdir();exe=directory/'time.exe';source=ROOT/'engine/tests/cpu_service_time_client.c'
        if compiler=='gcc':cmd=['C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe','-std=c11','-O2','-municode','-I'+str(ROOT/'engine/cpu/include'),str(source),'-o',str(exe)];env=dict(os.environ)
        else:cmd=[shutil.which('cl',path=msvc['PATH']),'/nologo','/std:c11','/O2','/D_CRT_SECURE_NO_WARNINGS','/I'+str(ROOT/'engine/cpu/include'),str(source),'/Fe'+str(exe),'/Fo'+str(directory)+'/'];env=msvc
        execute('build-'+compiler,cmd,env,b'');executables[str(exe)]=sha(exe)
        env=dict(env);env['LASECSIMUL_LQEMU_CLOCK']='rational'
        execute('fractional-'+compiler,[str(exe),str(provider),str(descriptor)],env,b'FRACTIONAL_SERVICE hz=12000000 period=250000/3 ownDistinctFromGlobal=1 phases=1,2 dormantPreserved=1 rebindGeneration=2 terminalClosed=1')
        env['LASECSIMUL_LQEMU_CLOCK']='legacy';core=a.final/('host-'+compiler)/'service.exe';executables[str(core)]=sha(core)
        execute('old-time-absent-'+compiler,[str(core),old['provider'],str(a.descriptor),'normal'],env,b'SERVICE_TIME rational=0 samples=0 generationChecked=64 outputPreserved=1 ownerRefused=1 readOnly=1')
        previous=json.loads((a.baseline/('legacy-'+compiler)/'report.json').read_text())
        probe=previous['runs'][0]['command'][0];client=next(row['command'][0] for row in previous['runs'] if row['label']=='isolated-sequential-0')
        executables[probe]=sha(probe);executables[client]=sha(client)
        execute('legacy-'+compiler,[sys.executable,str(ROOT/'engine/tests/run_checked_lifecycle.py'),'--client',client,'--probe',probe,'--provider',str(provider),'--descriptor',str(a.descriptor),'--output',str(a.output/('legacy-'+compiler))],env,b'"passed": true')
    for path,digest in inputs.items():assert sha(path)==digest,path
    own=a.output/'own-sources';own.mkdir()
    for path in inputs:
        target=own/(Path(path).relative_to(ROOT).as_posix()+'.txt');target.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(path,target)
    for file in generated.glob('*.xml'):shutil.copyfile(file,own/('generated-'+file.name+'.txt'))
    (own/'fractional.lqchip.hex.txt').write_text(descriptor.read_bytes().hex()+'\n')
    save(a.output/'report.json',dict(passed=True,inputs=inputs,executables=executables,provider=str(provider),providerSha256=sha(provider),oldProvider=old['provider'],oldProviderSha256=old['providerSha256'],descriptor=str(descriptor),descriptorSha256=sha(descriptor),runs=runs,scope='12 MHz construction profile for fractional clock oracle, not F405 silicon reset-clock approval; Core optional time capability absence and 12 native legacy lifecycle observations.'))
    print(json.dumps(dict(passed=True,fractionalClients=2,oldProviderCompatibility=2,legacyObservations=12)))
if __name__=='__main__':main()
