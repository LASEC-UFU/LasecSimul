"""Install a verified ARM DLL and its PE runtime closure in a versioned local folder.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
from native_packet_sdk import environment,sha,save
from test_context_retirement import verify
from test_service_api import ROOT


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','verification','functional','destination','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--reference-functional',type=Path,help='Accepted 470-case receipt for the public wire client, when functional is a fresh 232-case replay')
    a=p.parse_args();native=json.loads(a.native.read_text());checked=json.loads(a.verification.read_text());functional=json.loads(a.functional.read_text())
    assert native['passed'] and checked['passed'] and functional['passed'];verify(native)
    assert checked['nativeReportSha256']==sha(a.native) and native['sourceUnits']==722 and not native['nativeObjectReuse']
    if a.reference_functional:
        assert functional['functionalProcesses']==232 and functional['publicAbiProcesses']==8 and not functional['nativeObjectReuse']
        assert functional['inputs'][str(a.native.resolve())]==sha(a.native)
        wire_reference=json.loads(a.reference_functional.read_text());assert wire_reference['passed'] and wire_reference['functionalProcesses']==470
    else:
        assert functional['functionalProcesses']==470;wire_reference=functional
    source=Path(native['provider']).resolve();sdk=Path(native['sdkRoot']).resolve();tool=sdk/'bin/objdump.exe'
    assert sha(tool)==native['externalHashes'][str(tool)]
    destination=a.destination.resolve();out=a.output.resolve()
    assert destination.is_relative_to(ROOT/'build') and not destination.exists()
    assert not out.exists() and not out.is_relative_to(destination) and not destination.is_relative_to(out)
    out.mkdir(parents=True);destination.mkdir(parents=True)
    inputs={str(f.resolve()):sha(f) for f in (a.native,a.verification,a.functional,Path(__file__),tool)}
    if a.reference_functional:inputs[str(a.reference_functional.resolve())]=sha(a.reference_functional)
    files={};imports={};system=set();pending=[source];scanned=set();commands=[]
    env=environment(sdk)
    while pending:
        file=pending.pop();name=file.name.lower()
        if name in scanned:continue
        scanned.add(name);expected=native['providerSha256'] if file==source else native['externalHashes'][str(file)]
        assert sha(file)==expected;inputs[str(file)]=expected
        target=destination/file.name;shutil.copy2(file,target);assert sha(target)==expected;files[file.name]=expected
        log=out/(file.stem+'-imports.log');cmd=[str(tool),'-p',str(target)]
        with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=30)
        assert not r.returncode;commands.append(dict(name='imports-'+file.name,command=cmd,returncode=0,log=str(log),logSha256=sha(log)))
        names=re.findall(r'DLL Name:\s*(\S+)',log.read_text(errors='replace'));assert names
        imports[file.name]=names
        for dll in names:
            assert re.fullmatch(r'[A-Za-z0-9_.-]+\.dll',dll,re.I),dll
            candidate=(sdk/'bin'/dll).resolve()
            if candidate.is_file():
                assert candidate.is_relative_to(sdk) and str(candidate) in native['externalHashes'],dll
                pending.append(candidate)
            else:
                assert (Path(os.environ['SystemRoot'])/'System32'/dll).is_file() or dll.lower().startswith(('api-ms-win-','ext-ms-win-')),dll
                system.add(dll.lower())
    reference_path=next(Path(f) for f in wire_reference['inputs'] if Path(f).parent.name=='functional-v2')
    assert sha(reference_path)==wire_reference['inputs'][str(reference_path)];reference=json.loads(reference_path.read_text())
    smoke=next(r for r in wire_reference['commands'] if r['name']=='wire-gcc-168000000-fast')['command'].copy()
    executable=Path(smoke[0]).resolve();descriptor=Path(smoke[2]).resolve()
    for file,table in ((executable,wire_reference['inputs']),(descriptor,reference['inputs'])):
        assert sha(file)==table[str(file)];inputs[str(file)]=sha(file)
    smoke[1]=str(destination/source.name);windows=Path(os.environ['SystemRoot'])
    isolated=dict(os.environ)
    for key in list(isolated):
        if key.startswith(('LASECSIMUL_','LQEMU_')):isolated.pop(key)
    isolated['PATH']=';'.join(map(str,(destination,windows/'System32',windows)))
    isolated['LASECSIMUL_LQEMU_CLOCK']='rational'
    log=out/'load-without-sdk-path.log'
    with log.open('wb') as stream:r=subprocess.run(smoke,cwd=out,env=isolated,stdout=stream,stderr=subprocess.STDOUT,timeout=60)
    text=log.read_text(errors='replace');assert not r.returncode,(r.returncode,text[-1500:])
    assert 'RCU callbacks drained and thread joined; pending=0' in text and 'quarantined' not in text
    commands.append(dict(name='load-without-sdk-path',command=smoke,cwd=str(out),environment={'PATH':isolated['PATH'],'LASECSIMUL_LQEMU_CLOCK':'rational'},returncode=0,log=str(log),logSha256=sha(log)))
    manifest=destination/'runtime.json'
    save(manifest,dict(schema=1,kind='checked-arm-development-runtime',provider=source.name,providerSha256=native['providerSha256'],
        nativeReportSha256=sha(a.native),verificationSha256=sha(a.verification),files=files,imports=imports,systemRuntimeImports=sorted(system),
        compilerIncluded=False,sdkPathRequired=False,globalSettingsChanged=False,distributionLicenseApproval=False,fullAuditComplete=False))
    verify(native)
    for file,digest in inputs.items():assert sha(file)==digest,file
    for name,digest in files.items():assert sha(destination/name)==digest,name
    artifacts={str(destination/n):h for n,h in files.items()};artifacts[str(manifest)]=sha(manifest)
    for file in out.glob('*.log'):artifacts[str(file)]=sha(file)
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,provider=str(destination/source.name),
        providerSha256=native['providerSha256'],runtimeManifest=str(manifest),runtimeFiles=len(files),sdkPathRemoved=True,
        smokePassed=True,globalSettingsChanged=False,sourceProviderChanged=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,provider=str(destination/source.name),runtimeFiles=len(files),sdkPathRequired=False)))


if __name__=='__main__':main()
