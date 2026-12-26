"""Rebuild ARM using the restored SDK Python/compiler and copied configure inputs.
The generation Python and signature/bootstrap tooling remain explicit externals.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
from native_configured_recipe import validate, archive_runtime_profile, sha, save
from native_owned_bundle import inventory


def main():
    if not __debug__:
        raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('bundle','sdk-root','source-root','generator-python','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args()
    bundle,sdk,original,out=a.bundle.resolve(),a.sdk_root.resolve(),a.source_root.resolve(),a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    recipe=json.loads((bundle/'packet/recipe.json').read_text(encoding='utf-8'))
    before=inventory(bundle)
    frozen=validate(bundle/'packet',recipe)
    runtime=archive_runtime_profile(bundle/'packet',recipe,sdk,sdk/'bin/python.exe')
    inputs={str(f.resolve()):sha(f) for f in (bundle/'bundle.json',bundle/'packet/recipe.json',
        bundle/'packet/configuration-sdk.json',a.generator_python,Path(__file__),Path(__file__).with_name('native_configured_recipe.py'))}
    source=out/'configuration-inputs'
    source.mkdir()
    source_files={}
    for name,h in frozen['inventory'].items():
        src=original/name
        assert src.resolve().is_relative_to(original) and sha(src)==h,name
        target=source/name
        target.parent.mkdir(parents=True,exist_ok=True)
        shutil.copy2(src,target)
        assert sha(target)==h
        source_files[str(src)]=h
    save(out/'configuration-inputs.json',dict(files=source_files,copiedFiles=len(source_files),unchanged=True))
    env=dict(os.environ)
    for name in ('PYTHONPATH','PYTHONHOME','CPATH','C_INCLUDE_PATH','CPLUS_INCLUDE_PATH','LIBRARY_PATH','COMPILER_PATH','GCC_EXEC_PREFIX','INCLUDE','LIB'):
        env.pop(name,None)
    windows=Path(os.environ['SystemRoot'])
    env['PATH']=';'.join(map(str,(sdk/'bin',sdk.parent/'usr/bin',windows/'System32',windows)))
    env['PYTHONDONTWRITEBYTECODE']='1'
    env['PYTHONNOUSERSITE']='1'
    commands=[]

    def run(name,cmd):
        cmd=list(map(str,cmd))
        started,wall=datetime.now(timezone.utc).isoformat(),time.perf_counter()
        log=out/(name+'.log')
        with log.open('wb') as stream:
            result=subprocess.run(cmd,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT)
        commands.append(dict(name=name,command=cmd,cwd=str(out),startedUtc=started,
            elapsedSeconds=time.perf_counter()-wall,returncode=result.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands)
        assert not result.returncode,(name,log.read_text(errors='replace')[-4000:])
        return log

    probe=out/'runtime_probe.py'
    probe.write_bytes(b'''import json,os,sys,sysconfig,venv,ctypes
from pathlib import Path
from ctypes import wintypes
k=ctypes.WinDLL('kernel32',use_last_error=True)
enum=k.K32EnumProcessModules;enum.argtypes=[wintypes.HANDLE,ctypes.POINTER(wintypes.HMODULE),wintypes.DWORD,ctypes.POINTER(wintypes.DWORD)];enum.restype=wintypes.BOOL
k.GetCurrentProcess.restype=wintypes.HANDLE
get=k.GetModuleFileNameW;get.argtypes=[wintypes.HMODULE,wintypes.LPWSTR,wintypes.DWORD];get.restype=wintypes.DWORD
handles=(wintypes.HMODULE*1024)();needed=wintypes.DWORD()
assert enum(k.GetCurrentProcess(),handles,ctypes.sizeof(handles),ctypes.byref(needed)) and needed.value<=ctypes.sizeof(handles)
modules=[]
for h in handles[:needed.value//ctypes.sizeof(wintypes.HMODULE)]:
 buf=ctypes.create_unicode_buffer(32768);assert get(h,buf,len(buf));modules.append(str(Path(buf.value).resolve()))
print(json.dumps(dict(executable=sys.executable,prefix=sys.prefix,basePrefix=sys.base_prefix,path=sys.path,
 modules={n:str(Path(m.__file__).resolve()) for n,m in sorted(sys.modules.items()) if n!='__main__' and getattr(m,'__file__',None)},loadedPeModules=modules)))
''')
    inputs[str(probe)]=sha(probe)
    body=run('runtime',[sdk/'bin/python.exe','-I','-B',probe])
    observed=json.loads(body.read_text(encoding='utf-8'))
    assert Path(observed['prefix']).resolve()==sdk==Path(observed['basePrefix']).resolve()
    assert Path(observed['executable']).resolve().is_relative_to(sdk)
    assert all(Path(f).resolve().is_relative_to(sdk) for f in observed['path'])
    assert all(Path(f).resolve().is_relative_to(sdk) for f in observed['modules'].values())
    workspace=Path(__file__).resolve().parents[3]
    old_sdk=workspace.parent/'tools/msys64'
    assert not any(Path(f).resolve().is_relative_to(workspace) or Path(f).resolve().is_relative_to(old_sdk) for f in observed['loadedPeModules'])
    save(out/'runtime.json',observed)
    build=out/'native build with spaces'
    config=out/'configuration'
    command=[sdk/'bin/python.exe','-I','-B',bundle/'rebuild.py','build','--sdk-root',sdk,'--output',build,
        '--generator-python',a.generator_python.resolve(),'--configuration-source-root',source,
        '--configuration-sdk-root',sdk,'--configuration-python',sdk/'bin/python.exe','--configuration-work-root',config,'--jobs',2]
    save(out/'launch.json',dict(command=list(map(str,command)),cwd=str(out),configurationSdkFiles=17970,
        configurationInputFiles=len(source_files),compilerJobs=2,environment={k:env[k] for k in ('PATH','PYTHONDONTWRITEBYTECODE','PYTHONNOUSERSITE')},
        inputs=inputs,bundleManifestSha256=sha(bundle/'bundle.json')))
    run('native-build',command)
    native=json.loads((build/'report.json').read_text(encoding='utf-8'))
    assert native['passed'] and native['sourceUnits']==722 and not native['nativeObjectReuse']
    assert not any(Path(f).resolve().is_relative_to(workspace) for f in native['dependencyHashes'])
    for command in native['executions']:
        for value in command.get('command',[]):
            assert str(workspace).lower() not in value.lower() and str(old_sdk).lower() not in value.lower()
    archive_runtime_profile(bundle/'packet',recipe,sdk,sdk/'bin/python.exe')
    assert inventory(bundle)==before
    for f,h in {**inputs,**source_files}.items():
        assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,configurationSourceInputs=source_files,commands=commands,
        runtimeReport=str(out/'runtime.json'),runtimeReportSha256=sha(out/'runtime.json'),nativeReport=str(build/'report.json'),
        nativeReportSha256=sha(build/'report.json'),provider=native['provider'],providerSha256=native['providerSha256'],
        restoredSdkFilesVerified=17970,configurationInputsCopied=len(source_files),nativeUnits=722,nativeObjectReuse=False,
        configurationRuntimeOutsideWorkspace=True,compilerRuntimeOutsideWorkspace=True,workspaceDependencies=False,
        bundleUnchanged=True,sdkUnchanged=True,processAndFileClosureProved=False,compilerJobs=2,
        generatorPythonExternal=True,signatureBootstrapExternal=True,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,providerSha256=native['providerSha256'],nativeUnits=722)))


if __name__=='__main__':
    main()
