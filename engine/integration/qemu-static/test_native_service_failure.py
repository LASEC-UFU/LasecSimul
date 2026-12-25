"""Native ARM service failed-bootstrap teardown, with protected object reuse.
Diagnostic hooks live only in probe DLLs; a separate product DLL has no hooks.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import ctypes
from datetime import datetime,timezone
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import time
from native_packet_sdk import environment,sha,save
from test_context_retirement import verify

ROOT=Path(__file__).resolve().parents[3]


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--worker',action='store_true')
    for name in ('native','core-baseline','output','provider','descriptor','sdk-root'):p.add_argument('--'+name,type=Path)
    p.add_argument('--stage',type=int,default=0);p.add_argument('--mode',type=int,default=0)
    p.add_argument('--count',type=int,default=1);p.add_argument('--slot',type=int,default=0);p.add_argument('--two-core',action='store_true')
    p.add_argument('--case-filter');a=p.parse_args()
    if a.worker:
        cookie=os.add_dll_directory(str(a.sdk_root/'bin'));dll=ctypes.CDLL(str(a.provider.resolve()))
        function=dll.lq_tcg_service_failure_probe;function.argtypes=[ctypes.c_void_p,ctypes.c_size_t,*([ctypes.c_uint]*4)];function.restype=ctypes.c_int
        raw=a.descriptor.read_bytes();image=ctypes.create_string_buffer(raw);result=function(image,len(raw),a.stage,a.mode,a.count,a.slot)
        print('SERVICE_FAILURE_WORKER return='+str(result),flush=True);os._exit(0 if not result else result)
    assert a.native and a.core_baseline and a.output
    native=json.loads(a.native.read_text(encoding='utf-8'));verify(native);assert native['passed'] and native['sourceUnits']==722
    core=json.loads(a.core_baseline.read_text(encoding='utf-8'));assert core['passed'];descriptor=Path(next(r for r in core['commands'] if r['name']=='native-client-0')['command'][2]).resolve()
    bound={Path(f).resolve():h for group in ('inputs','protected','artifacts','tools') for f,h in core.get(group,{}).items()};assert sha(descriptor)==bound[descriptor]
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);old=Path(native['provider']).parent;sdk=Path(native['sdkRoot']);env=environment(sdk)
    names=['engine/cpu/tcg/arm_runtime.c','engine/cpu/tcg/arm_service.inc',
        'engine/integration/qemu-static/arm-service-failure-probe.inc','engine/integration/qemu-static/tcg-arm-empty-rollback-test.inc',
        'engine/integration/qemu-static/test_native_service_failure.py','engine/integration/qemu-static/native_packet_sdk.py','engine/integration/qemu-static/test_context_retirement.py',
        'engine/cpu/tcg/arm_core.c','engine/cpu/tcg/arm_service.h']
    inputs={str((ROOT/n).resolve()):sha(ROOT/n) for n in names};inputs.update({str(a.native.resolve()):sha(a.native),str(a.core_baseline.resolve()):sha(a.core_baseline),str(descriptor):sha(descriptor)})
    save(out/'epoch.json',dict(inputs=inputs))
    for name in names:
        file=out/'own-sources'/name;file.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(ROOT/name,file)
    commands=[];cases=[];builds={}
    def run(name,argv,cwd,settings=env,success=True,marker=None):
        wall=time.perf_counter();started=datetime.now(timezone.utc).isoformat()
        result=subprocess.run(list(map(str,argv)),cwd=cwd,env=settings,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=90)
        log=out/(name+'.log');log.write_bytes(result.stdout);commands.append(dict(name=name,command=list(map(str,argv)),cwd=str(cwd),returncode=result.returncode,
            successExpected=success,startedUtc=started,elapsedSeconds=time.perf_counter()-wall,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert (result.returncode==0 if success else result.returncode!=0) and (marker is None or marker in result.stdout),(name,result.stdout.decode(errors='replace')[-2500:])
        return result.stdout
    rows=[next(row for row in native['commands'] if any(Path(v).name==name for v in row['command'])) for name in ('arm_runtime.c','arm_core.c')]
    old_rsp_token=next(v for v in native['linkCommand'] if v.startswith('@'));old_rsp=Path(old_rsp_token[1:])
    objects=shlex.split(old_rsp.read_text());assert all(objects.count(row['output'])==1 for row in rows)
    for label in ('baseline-probe','candidate-probe','product'):
        directory=out/label;directory.mkdir();stage=directory/'source';shutil.copytree(old/'source',stage,copy_function=shutil.copy2)
        project=stage/'project/engine/cpu/tcg';assert project.is_dir()
        if label!='baseline-probe':
            for name in ('arm_runtime.c','arm_service.inc','arm_core.c','arm_service.h'):shutil.copy2(ROOT/'engine/cpu/tcg'/name,project/name)
        if label!='product':
            probe=directory/'probe';probe.mkdir();shutil.copy2(ROOT/names[2],probe/'probe.inc')
            text=(ROOT/names[3]).read_text(encoding='utf-8').split('static void *registered_held_reader',1)[0]
            anchor='void __wrap_qdev_prop_set_string(DeviceState *device,const char *name,const char *value)\n{'
            assert text.count(anchor)==1
            text=text.replace(anchor,anchor+'\n    if(!strcmp(name,"cpu-type") && object_dynamic_cast(OBJECT(device),TYPE_ARMV7M)) {\n        service_build_guard_probe();\n        if(probe_seen++==probe_slot)empty_fault=probe_stage;\n    }')
            (probe/'probe-hooks.inc').write_text(text,encoding='utf-8')
            prefix='\n#define SERVICE_CLEANUP_READY(s) 0\n#define SERVICE_BUILD_GUARDS 0\n' if label=='baseline-probe' else '\n'
            with (project/'arm_runtime.c').open('ab') as file:file.write((prefix+'#include "'+(probe/'probe.inc').as_posix()+'"\n').encode())
        # Inventory paths can mix separators. Replace the stage root in both
        # recorded spellings; no old source/object is changed.
        def relocate(value):
            return value.replace((old/'source').as_posix(),stage.as_posix()).replace(str(old/'source'),str(stage))
        dependencies={};replacements={};compiled=[]
        allowed={f.resolve() for f in stage.rglob('*') if f.is_file()}|{Path(f).resolve() for f in native['externalHashes']}
        if label!='product':allowed|={f.resolve() for f in (directory/'probe').iterdir()}
        for index,row in enumerate(rows):
            command=[relocate(v) for v in row['command']];obj=directory/('changed-%d.obj'%index)
            for flag,value in (('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))):command[command.index(flag)+1]=value
            cwd=Path(relocate(row['cwd']));cwd.mkdir(parents=True,exist_ok=True);run(label+'-compile-'+str(index),command,cwd)
            body=re.split(r':\s+',Path(str(obj)+'.d').read_text().replace('\\\n',' '),maxsplit=1)[1]
            for name in re.findall(r'(?:\\[ \t#]|[^\s])+',body):
                file=Path(re.sub(r'\\([ \t#])',r'\1',name).replace('$$','$'));file=file.resolve() if file.is_absolute() else (cwd/file).resolve()
                assert file in allowed,file;dependencies[str(file)]=sha(file)
            replacements[row['output']]=str(obj);compiled.append(dict(row,command=command,output=str(obj),cwd=str(cwd)))
        rsp=directory/'objects.rsp';rsp.write_text('\n'.join(shlex.quote(replacements.get(v,v)) for v in objects)+'\n',encoding='utf-8')
        link=list(native['linkCommand']);link[link.index(old_rsp_token)]='@'+str(rsp);provider=directory/'service.dll';link[link.index('-o')+1]=str(provider)
        link=[('-Wl,-Map,'+str(directory/'provider.map')) if v.startswith('-Wl,-Map,') else v for v in link]
        if label!='product':link+=['-Wl,--wrap=sysbus_realize','-Wl,--wrap=qdev_prop_set_string','-Wl,--wrap=object_property_set_bool']
        run(label+'-link',link,Path(rows[0]['cwd']))
        object_hashes={k:v for k,v in native['objectHashes'].items() if k not in replacements};object_hashes.update({file:sha(file) for file in replacements.values()})
        original_objects={Path(file).resolve() for file in replacements}
        linked={file:digest for file,digest in native['linkInputHashes'].items() if Path(file).resolve() not in original_objects}
        linked[str(rsp)]=sha(rsp);linked.update({file:sha(file) for file in replacements.values()})
        record=dict(passed=True,provider=str(provider),providerSha256=sha(provider),sourceUnits=722,nativeObjectReuse=True,
            reusedObjects=720,recompiledUnits=2,sdkRoot=str(sdk),sourceHashes={str(f):sha(f) for f in stage.rglob('*') if f.is_file()},
            dependencyHashes=dependencies,externalHashes=native['externalHashes'],objectHashes=object_hashes,linkInputHashes=linked,
            commands=compiled,linkCommand=link,
            diagnosticHooks=label!='product',fullNativeRebuild=False,fullAuditComplete=False)
        save(directory/'report.json',record);builds[label]=record;verify(record)
    # The prior DLL owns but refuses the late failed graph. Observe this
    # boundary in separate processes; never force-free its retained handles.
    plan=[('baseline-probe',stage,1,clock,count,0) for stage in (6,11) for clock in ('legacy','rational') for count in ((1,2) if a.two_core else (1,))]
    plan += [('candidate-probe',stage,mode,clock,1,0) for stage in range(1,12) for mode in (0,2) for clock in ('legacy','rational')]
    plan += [('candidate-probe',stage,4,clock,1,0) for stage in (6,9,11) for clock in ('legacy','rational')]
    if a.two_core:
        plan += [('candidate-probe',stage,mode,clock,2,slot) for stage in range(1,12) for mode in (0,2) for clock in ('legacy','rational') for slot in (0,1)]
        plan += [('candidate-probe',stage,4,clock,2,slot) for stage in (6,9,11) for clock in ('legacy','rational') for slot in (0,1)]
        plan += [('candidate-probe',stage,8,clock,2,1) for stage in (1,4,6,11) for clock in ('legacy','rational')]
    for label,stage,mode,clock,count,slot in plan:
        settings=dict(env);settings['LASECSIMUL_LQEMU_CLOCK']=clock
        name='%s-%d-%d-%s-c%d-s%d'%(label,stage,mode,clock,count,slot)
        if a.case_filter and a.case_filter not in name:continue
        argv=[sys.executable,str(Path(__file__).resolve()),'--worker','--provider',builds[label]['provider'],'--descriptor',str(descriptor),'--sdk-root',str(sdk),'--stage',str(stage),'--mode',str(mode),'--count',str(count),'--slot',str(slot)]
        body=run(name,argv,out,settings,marker=b'SERVICE_FAILURE_OBSERVATION' if label=='baseline-probe' else b'SERVICE_FAILURE_RESULT')
        if label!='baseline-probe':assert ('guards=%d'%(14 if slot else 6)).encode() in body
        cases.append(dict(name=name,stage=stage,mode=mode,clock=clock,count=count,slot=slot,baseline=label=='baseline-probe',passed=True));save(out/'cases.json',cases)
    for file,digest in inputs.items():assert sha(file)==digest,file
    verify(native)
    for record in builds.values():verify(record)
    if a.case_filter:
        assert cases
        save(out/'diagnostic-report.json',dict(passed=True,diagnosticOnly=True,caseFilter=a.case_filter,inputs=inputs,commands=commands,cases=cases,
            fullMatrixAccepted=False,fullAuditComplete=False))
        print(json.dumps(dict(passed=True,diagnosticOnly=True,cases=len(cases))));return
    save(out/'report.json',dict(passed=True,inputs=inputs,commands=commands,cases=cases,builds={k:str(out/k/'report.json') for k in builds},
        baselineRefusals=8 if a.two_core else 4,failedBootstrapClosures=158 if a.two_core else 50,requestedCores=2 if a.two_core else 1,nativeObjectReuse=True,fullNativeRebuild=False,
        twoCoreM4FailureMatrixAccepted=a.two_core,runtimeRestartAccepted=False,unloadAccepted=False,fullR01Complete=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,failedBootstrapClosures=158 if a.two_core else 50,productProviderSha256=builds['product']['providerSha256'])))


if __name__=='__main__':main()
