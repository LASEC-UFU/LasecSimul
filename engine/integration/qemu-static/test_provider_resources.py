"""Validate the relocated owned resource, MSVC RC alternative and real CPU clients.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import time
from provider_resource_info import inspect
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ('baseline','native','packet','corpus','output'):parser.add_argument('--'+key,type=Path,required=True)
    args=parser.parse_args();out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    baseline,native,corpus=[json.loads(getattr(args,k).read_text(encoding='utf-8')) for k in ('baseline','native','corpus')]
    recipe=json.loads((args.packet/'recipe.json').read_text(encoding='utf-8'));change=json.loads((args.packet/'resource-change.json').read_text(encoding='utf-8'))
    assert baseline['passed'] and baseline['full'] and native['passed'] and native['sourceUnits']==916 and not native['nativeObjectReuse']
    assert corpus['passed'] and not corpus['smoke'] and recipe['referenceProviderSha256']==baseline['providerSha256']
    assert sha(args.packet/'recipe.json')==native['recipeSha256']==change['recipeSha256']
    assert change['changedUnits']==1 and change['unchangedUnits']==915 and change['replayJobLimit']==2
    protected={str(getattr(args,k).resolve()):sha(getattr(args,k)) for k in ('baseline','native','corpus')}
    for path in (args.packet/'recipe.json',args.packet/'recipe.sha256',args.packet/'replay.py',args.packet/'resource-change.json'):protected[str(path.resolve())]=sha(path)
    for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):
        for name,digest in native[group].items():assert sha(name)==digest,name;protected[name]=digest
    for group in ('inputs','protected','artifacts','tools'):
        for name,digest in corpus[group].items():assert sha(name)==digest,name;protected[name]=digest
    for name,digest in baseline['hostExecutables'].items():assert sha(name)==digest,name;protected[name]=digest
    for name,record in recipe['files'].items():assert sha(args.packet/name)==record['templateSha256'];protected[str((args.packet/name).resolve())]=record['templateSha256']
    inputs={str(ROOT/p):sha(ROOT/p) for p in ('engine/cpu/platform/windows/provider_version.rc','engine/integration/qemu-static/prepare_provider_resources.py',
        'engine/integration/qemu-static/provider_resource_info.py','engine/integration/qemu-static/test_provider_resources.py','engine/integration/qemu-static/test_service_api.py')}
    old=Path(baseline['provider']);provider=Path(native['provider']);assert sha(old)==baseline['providerSha256'] and sha(provider)==native['providerSha256']
    protected[str(old)]=sha(old);protected[str(provider)]=sha(provider)
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LASECSIMUL_LQEMU_','LASECSIMUL_TEST_','LQEMU_')):env.pop(key)
    compiler=Path(native['linkCommand'][0]);env['PATH']=str(compiler.parent)+';'+env['PATH']
    msvc=vc_environment();rc=shutil.which('rc',path=msvc['PATH']);cvtres=shutil.which('cvtres',path=msvc['PATH']);assert rc and cvtres
    objdump=compiler.with_name('objdump.exe');tools={name:sha(name) for name in (rc,cvtres,str(compiler),str(objdump),str(Path(sys.executable)))}
    commands=[];artifacts={};runs=[]
    def run(name,command,current=env,timeout=180,expected=0,cwd=ROOT):
        command=list(map(str,command));begin=time.monotonic();p=subprocess.run(command,cwd=cwd,env=current,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
        log=out/(name+'.log');log.write_bytes(p.stdout);commands.append(dict(name=name,command=command,returncode=p.returncode,expectedReturncode=expected,
            seconds=time.monotonic()-begin,log=log.name,logSha256=sha(log),cwd=str(cwd),environment={k:v for k,v in current.items() if k.startswith('LASECSIMUL_LQEMU_')}))
        save(out/'commands.json',commands);assert p.returncode==expected,(name,p.stdout[-7000:].decode(errors='replace'))
        return p.stdout.decode(errors='replace')
    # SDK RC -> RES -> COFF, then link using the SAME native object/archive pool. This is
    # resource-compiler interoperability, never an MSVC native-provider rebuild.
    res=out/'provider-version.res';coff=out/'provider-version-msvc.obj';dll=out/'lqemu-cpu-arm-msvc-resource.dll'
    run('msvc-resource',[rc,'/nologo','/fo',res,ROOT/'engine/cpu/platform/windows/provider_version.rc'],msvc)
    run('msvc-cvtres',[cvtres,'/NOLOGO','/MACHINE:X64','/OUT:'+str(coff),res],msvc)
    link=list(native['linkCommand']);response_token=next(t for t in link if t.startswith('@'));response=Path(response_token[1:]);tokens=shlex.split(response.read_text())
    resource=next(r for r in native['commands'] if r['resource']);resource_path=Path(resource['output']).resolve()
    assert sum(Path(t).resolve()==resource_path for t in tokens)==1
    tokens=[str(coff) if Path(t).resolve()==resource_path else t for t in tokens]
    rsp=out/'msvc-resource.rsp';rsp.write_text('\n'.join(shlex.quote(t) for t in tokens)+'\n')
    link=[('@'+str(rsp)) if t==response_token else '-Wl,-Map,'+str(out/'msvc-resource.map') if t.startswith('-Wl,-Map,') else t for t in link]
    link[link.index('-o')+1]=str(dll)
    run('msvc-resource-link',link,cwd=native['commands'][0]['cwd'])
    for p in (res,coff,dll,rsp,out/'msvc-resource.map'):artifacts[str(p)]=sha(p)
    infos={'baseline':inspect(old),'gcc':inspect(provider),'msvc-resource':inspect(dll)}
    expected_strings=dict(CompanyName='LasecSimul contributors',FileDescription='Experimental LQEMU CPU provider (QEMU components)',
        FileVersion='0.1.0-experimental',InternalName='lqemu-cpu-arm',OriginalFilename='lqemu-cpu-arm.dll',ProductName='LasecSimul LQEMU',
        ProductVersion='0.1.0-experimental',Comments='Contains QEMU components; see corresponding source and notices.')
    for name in ('gcc','msvc-resource'):
        info=infos[name];assert info['resourceTypes']==[16] and info['fileType']==2 and info['fileFlags']==2 and info['fileVersion']==[0,1,0,0]
        assert info['translations']==[0x409,1200] and info['strings']['040904b0']==expected_strings and info['loadedAsDataOnly']
    assert infos['baseline']['fileType']==1 and set(infos['baseline']['resourceTypes'])=={3,14,16}
    renamed=out/'c\u00f3pia de recurso LQEMU.dll';shutil.copy2(provider,renamed);infos['unicode-copy']=inspect(renamed)
    assert infos['unicode-copy']['strings']==infos['gcc']['strings'];artifacts[str(renamed)]=sha(renamed)
    save(out/'resources.json',infos)
    def exports(name,path):
        text=run('exports-'+name,[objdump,'-p',path])
        section=text.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        names=re.findall(r'^\s*\[\s*\d+\]\s+\+base\[\s*\d+\]\s+[0-9a-f]+\s+(\S+)',section,re.M)
        assert len(names)>195;return names
    exported=exports('baseline',old)
    for label,path in (('gcc',provider),('msvc-resource',dll)):assert exports(label,path)==exported
    # Existing GCC/MSVC clients exercise both clock modes and session/IRQ/debug
    # contracts; immutable executable bytes and descriptors are bound here.
    for label,path in (('gcc',provider),('msvc-resource',dll)):
        for i,case in enumerate(baseline['runs']):
            assert case['passed'];command=list(case['command']);assert Path(command[1]).resolve()==old.resolve();command[1]=str(path)
            for filename in (command[0],command[2]):protected[filename]=sha(filename)
            current=dict(env)
            if case['clock']!='inherited':current['LASECSIMUL_LQEMU_CLOCK']=case['clock']
            name=f'client-{label}-{i}';text=run(name,command,current)
            prior_log=args.baseline.parent/case['log'];assert sha(prior_log)==case['logSha256'];protected[str(prior_log.resolve())]=sha(prior_log)
            signature=('CORE_SERVICE sessions=65 cores=2 reusable=1' if case['mode'] in ('normal','frontier','throw') else
                'SERVICE_ABI size=64 version=1' if case['mode']=='abi' else 'Idle query client: capability=1 queries=2 readonly=1')
            assert signature in text;runs.append(dict(name=name,kind='client',provider=label,compiler=case['compiler'],mode=case['mode'],clock=case['clock'],passed=True))
    # Real M3 + Arduino/libsam ADC/IRQ/wires; compare all recorded traces with
    # the accepted provider. No C++ or firmware recompilation is performed.
    host=Path(corpus['build'])/'checked_sam3x_arduino_adc_corpus_test.exe'
    for label,path in (('gcc',provider),('msvc-resource',dll)):
        for case in corpus['runs']:
            if case['kind']!='native' or case['factor'] not in ('0','3') or case['origin']!=0:continue
            old_command=next(c for c in corpus['commands'] if c['name']==case['name']);command=[str(host),str(path),*old_command['command'][2:]]
            current=dict(env);current.update(old_command['environment']);name=label+'-'+case['name'];text=run(name,command,current)
            source=args.corpus.parent/old_command['log'];assert sha(source)==old_command['logSha256'];protected[str(source.resolve())]=sha(source)
            extract=lambda s:[l for l in s.splitlines() if l.startswith(('ARDUINO TRACE ','ARDUINO STATE '))]
            assert extract(text)==extract(source.read_bytes().decode(errors='replace')),name
            runs.append(dict(name=name,kind='arduino',provider=label,factor=case['factor'],mode=case['mode'],idle=case['idle'],epochs=case['epochs'],passed=True))
    # Fail before any dependency scan/compile when callers exceed the PC cap.
    bad=out/'too-many-jobs';text=run('reject-jobs3',[sys.executable,args.packet/'replay.py','build','--packet',args.packet,'--output',bad,'--jobs','3'],expected=1)
    assert not bad.exists() and 'jobs must be between 1 and 2' in text
    optimized=out/'optimized';text=run('reject-optimized',[sys.executable,'-O',args.packet/'replay.py','build','--packet',args.packet,'--output',optimized,'--jobs','2'],expected=1)
    assert not optimized.exists() and 'verification requires Python without -O' in text
    # Minimal resource-only recipes exercise the same strict preflight without
    # repeating 915 unrelated dependency scans. Neither case may compile/link.
    rc_key=next(k for k in recipe['files'] if k.endswith('/provider_version.rc'))
    for control in ('changed-source','outside-include'):
        packet=out/('negative-'+control);packet.mkdir();probe=copy.deepcopy(recipe)
        probe['files']={rc_key:copy.deepcopy(recipe['files'][rc_key])};probe['units']=[copy.deepcopy(next(r for r in recipe['units'] if r['resource']))]
        probe['archives']=[];probe['explicit']=[0]
        dest=packet/rc_key;dest.parent.mkdir(parents=True);shutil.copy2(args.packet/rc_key,dest);shutil.copy2(args.packet/'replay.py',packet/'replay.py')
        if control=='changed-source':dest.write_bytes(dest.read_bytes()+b'\n/* deliberate unrecorded change */\n')
        else:
            header=out/'deliberate-outside-resource-header.h';header.write_text('#define LQEMU_RESOURCE_OUTSIDE_CONTROL 1\n')
            dest.write_bytes(dest.read_bytes()+('\n#include "'+header.as_posix()+'"\n').encode())
            probe['files'][rc_key]['templateSha256']=sha(dest);artifacts[str(header)]=sha(header)
        save(packet/'recipe.json',probe);(packet/'recipe.sha256').write_text(sha(packet/'recipe.json')+'\n')
        target=out/(control+'-rejected-build')
        text=run('reject-'+control,[sys.executable,packet/'replay.py','build','--packet',packet,'--output',target,'--jobs','2'],expected=1)
        assert not (target/'prebuild.json').exists() and not list(target.rglob('*.obj'))
        assert ('dependency outside packet/toolchain closure' in text) if control=='outside-include' else 'provider_version.rc' in text
        for path in packet.rglob('*'):
            if path.is_file():artifacts[str(path)]=sha(path)
    for group in (inputs,protected,artifacts,tools):
        for name,digest in group.items():assert sha(name)==digest,name
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,tools=tools,commands=commands,runs=runs,
        resources=infos,exportedNames=exported,provider=str(provider),providerSha256=sha(provider),msvcResourceProvider=str(dll),msvcResourceProviderSha256=sha(dll),
        baselineProviderSha256=sha(old),sourceUnits=916,fullGccNativeRebuild=True,msvcNativeProviderRebuild=False,msvcResourceOnly=True,
        removedUpstreamIcon=True,fullLicenseApproval=False,fullR02Complete=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,exports=len(exported),clientCases=sum(r['kind']=='client' for r in runs),arduinoCases=sum(r['kind']=='arduino' for r in runs),
        arduinoEpochs=sum(r.get('epochs',0) for r in runs),output=str(out))))


if __name__=='__main__':main()
