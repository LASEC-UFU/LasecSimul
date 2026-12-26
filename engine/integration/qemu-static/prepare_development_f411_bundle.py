"""Copy the verified official main and ARM runtime into a local versioned bundle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
from test_service_api import ROOT,sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('core','runtime','editor','destination','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();core=json.loads(a.core.read_text());runtime=json.loads(a.runtime.read_text());editor=json.loads(a.editor.read_text())
    assert core['passed'] and runtime['passed'] and editor['passed'] and core['productionMain']
    assert editor['epochs']==28 and editor['baselineHistoriesEqual'] and editor['sdkPathRemoved']
    assert editor['core']==core['core'] and editor['provider']==runtime['provider']
    for report in (core,runtime,editor):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    destination=a.destination.resolve();out=a.output.resolve()
    assert destination.is_relative_to(ROOT/'build') and not destination.exists() and not out.exists()
    assert not out.is_relative_to(destination) and not destination.is_relative_to(out)
    out.mkdir(parents=True);destination.mkdir(parents=True)
    inputs={str(f.resolve()):sha(f) for f in (a.core,a.runtime,a.editor,Path(__file__))}
    executable=Path(core['core']);provider=Path(runtime['provider']);native=json.loads(Path(runtime['runtimeManifest']).read_text())
    tool=next(Path(f) for f in runtime['inputs'] if Path(f).name=='objdump.exe');assert sha(tool)==runtime['inputs'][str(tool)]
    inputs[str(tool)]=sha(tool);files={};imports={};system=set();commands=[]
    sources=[executable,*[provider.parent/name for name in native['files']]]
    for file in sources:
        assert file.name not in files;digest=sha(file)
        assert digest==(core['artifacts'][str(file)] if file==executable else native['files'][file.name])
        shutil.copy2(file,destination/file.name);assert sha(destination/file.name)==digest
        files[file.name]=digest;inputs[str(file)]=digest
    env=dict(os.environ);windows=Path(os.environ['SystemRoot']);env['PATH']=';'.join(map(str,(destination,windows/'System32',windows)))
    for name in files:
        cmd=[str(tool),'-p',str(destination/name)];log=out/(name+'-imports.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=30)
        assert not r.returncode,(name,r.returncode)
        names=re.findall(r'DLL Name:\s*(\S+)',log.read_text(errors='replace'));assert names
        imports[name]=names;commands.append(dict(name=name,command=cmd,returncode=0,log=str(log),logSha256=sha(log)))
        for dependency in names:
            assert re.fullmatch(r'[A-Za-z0-9_.-]+\.dll',dependency,re.I)
            if dependency.lower() in {n.lower() for n in files}:continue
            assert (windows/'System32'/dependency).is_file() or dependency.lower().startswith(('api-ms-win-','ext-ms-win-')),dependency
            system.add(dependency.lower())
    main_path=destination/executable.name;provider_path=destination/provider.name;manifest=destination/'runtime.json'
    save(manifest,dict(schema=1,kind='f411-development-main-runtime',core=executable.name,provider=provider.name,files=files,
        imports=imports,systemRuntimeImports=sorted(system),providerSha256=runtime['providerSha256'],
        compilerIncluded=False,sdkPathRequired=False,globalSettingsChanged=False,cleanBuild=False,distributionLicenseApproval=False,fullAuditComplete=False))
    artifacts={str(destination/name):digest for name,digest in files.items()};artifacts[str(manifest)]=sha(manifest)
    artifacts.update({str(f):sha(f) for f in out.glob('*.log')})
    for file,digest in inputs.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,core=str(main_path),provider=str(provider_path),
        providerSha256=runtime['providerSha256'],runtimeManifest=str(manifest),runtimeFiles=len(files),productionMain=True,
        sdkPathRemoved=True,smokePassed=True,sourceMainAndRuntimePreviouslyValidated=True,relocatedEditorValidationPending=True,
        globalSettingsChanged=False,developmentCacheUsed=True,cleanBuild=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,core=str(main_path),provider=str(provider_path),files=len(files))))


if __name__=='__main__':main()
