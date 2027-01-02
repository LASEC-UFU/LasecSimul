# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare the per-instance capability, its disabled path and the old provider."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('native','reference','prototype','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();native=json.loads(args.native.read_text());base=json.loads(args.reference.read_text())
    verify(native);verify(base);prototype=json.loads(args.prototype.read_text());assert prototype['passed']
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);inputs={str(file.resolve()):sha(file) for file in (args.native,args.reference,args.prototype,Path(__file__))}
    source=ROOT/'engine/tests/cpu_io_admission.c';inputs[str(source)]=sha(source);shutil.copy2(source,out/source.name)
    for file in (ROOT/'engine/cpu/include').rglob('*.h'):inputs[str(file.resolve())]=sha(file)
    compiler=Path('C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe');inputs[str(compiler)]=sha(compiler)
    env=dict(os.environ);env['PATH']=str(compiler.parent)+';'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    commands=[];runs=[]

    def run(name,argv):
        argv=list(map(str,argv));log=out/(name+'.log')
        with log.open('wb') as stream:result=subprocess.run(argv,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=120)
        commands.append(dict(name=name,command=argv,returncode=result.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);text=log.read_text(encoding='utf-8',errors='replace');assert not result.returncode,(name,text[-2500:]);return text

    client=out/'client.exe';run('compile-client',[compiler,'-std=c11','-O2','-municode','-I'+str(ROOT/'engine/cpu/include'),
        '-MD','-MT','admission-client','-MF',out/'client.d',out/source.name,'-o',client])
    for file in dependencies((out/'client.d').read_bytes(),ROOT):inputs[str(file)]=sha(file)
    descriptor=next(row['command'][2] for row in prototype['commands'] if row['name']=='16000000-v0-exclusive-reference')
    inputs[str(Path(descriptor).resolve())]=sha(descriptor)
    for hz in (16000000,12000000):
      for variant in range(8):
        command=next(row['command'] for row in prototype['commands'] if row['name']==f'{hz}-v{variant}-exclusive-reference')
        firmware=Path(command[3]);assert sha(firmware)==prototype['artifacts'][str(firmware.resolve())]
        inputs[str(firmware.resolve())]=sha(firmware)
        for backend in ('exclusive','service'):
          group=[]
          for kind,provider,mode in [('reference',base['provider'],0),('disabled',native['provider'],0),('enabled',native['provider'],1),('atomic',native['provider'],2)]:
            name=f'{hz}-v{variant}-{backend}-{kind}';body=run(name,[client,provider,descriptor,firmware,backend,mode,variant,hz]);lines=body.splitlines()
            record=dict(name=name,hz=hz,variant=variant,backend=backend,kind=kind,
                events=[json.loads(line.split('=',1)[1]) for line in lines if line.startswith('io=')],
                states=[json.loads(line.split('=',1)[1]) for line in lines if line.startswith('state=')],
                result=json.loads(next(line.split('=',1)[1] for line in lines if line.startswith('rendezvousResult='))),
                lifecycle=[json.loads(line.split('=',1)[1]) for line in lines if line.startswith('admissionLifecycle=')])
            assert record['result']['passed'] and record['result']['handlesCleared']
            assert (len(record['lifecycle'])==0 if kind=='reference' else len(record['lifecycle'])==1)
            runs.append(record);group.append(record);save(out/'runs.json',runs)
          reference,disabled,enabled,atomic=group
          assert reference['events']==disabled['events']==enabled['events']==atomic['events']
          assert reference['states']==disabled['states']
          position=0
          for state in enabled['states']:
              while position<len(reference['states']) and reference['states'][position]!=state:position+=1
              assert position<len(reference['states']),(name,state)
          assert reference['result']['ramHex']==disabled['result']['ramHex']==enabled['result']['ramHex']==atomic['result']['ramHex']
    verify(native);verify(base)
    for file,digest in inputs.items():assert sha(file)==digest,file
    artifacts={str(file):sha(file) for file in out.iterdir() if file.is_file()}
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,runs=runs,processes=128,
        lifecycleProcesses=96,oldProviderProcesses=32,atomicAdmissionProcesses=32,frequenciesHz=[16000000,12000000],patterns=8,
        nativeReport=str(args.native.resolve()),referenceReport=str(args.reference.resolve()),
        coreSchedulerIntegrated=False,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,processes=128,output=str(out))))


if __name__=='__main__':main()
