"""Audit complete QOM instance retirement, in-flight frees and admission closure.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,shlex,subprocess,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--root',type=Path,required=True);p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    own=Path(__file__).read_bytes();items={};campaigns=[];proofs={};snapshots=[];headers=set()
    mmio_expected=[(0,1,3,250),(0,0,4,312),(2,1,3,812),(2,0,4,875)]
    controls={'instances-ignore-live':'instances_static_refused && instances_live_refused && instances_retiring_refused && instances_storage_freed==1','instances-ignore-retiring':'instances_static_refused && instances_live_refused && instances_retiring_refused && instances_storage_freed==1','instances-skip-unassigned':'state->unassigned==1','instances-late-new':'QOM instance operation after terminal registry close','instances-late-initialize':'QOM instance operation after terminal registry close'}
    for label in ('baseline','matrix','matrix-fiber','deep',*controls):
        dist=a.root/('arm-qom-instances-final-'+label);report=dist.with_suffix('.json');r=json.loads(report.read_text())
        matrix=label in ('baseline','matrix','matrix-fiber','deep');control=label if label in controls else None
        assert r['passed'] and r['integrateRoots'] and r['callerFiber']==(label=='matrix-fiber') and not r['runtimeFailure'] and r['failureMatrix']==matrix
        assert r['retireQomRoots'] and r['sealQomInstances']==(label!='baseline') and r['qomNativeTree']==(label!='deep') and r['qomPublicOnly']==(label!='deep')
        assert r['control']==(control or 'normal')
        expected={(clock,stage) for clock in ('legacy','rational') for stage in (range(12) if matrix else (0,))}
        assert len(r['runs'])==len(expected) and {(run['clock'],run['runtimeFailure']) for run in r['runs']}==expected
        manifest=json.loads((dist/'prebuild-sources.json').read_text());members=json.loads((dist/'prebuild-source-members.json').read_text())
        assert manifest==r['sourceBindings'] and sha(dist/'prebuild-sources.zip')==r['sourceZipSha256']
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            assert set(z.namelist())==set(members.values())
            for path,digest in manifest.items():assert sha(path)==digest==hashlib.sha256(z.read(members[path])).hexdigest(),path
        for group in ('objects','linkedObjects','preserved','headerBindings','archiveInputs'):
            for path,digest in r[group].items():assert sha(path)==digest,path
        headers.update(r['headerBindings']);assert r['inventoryInputsVerified']>0
        for path,digest in r['headerBindings'].items():assert manifest[path]==digest
        exe=dist/'machine-test.exe';assert sha(exe)==r['executableSha256']
        link=r['commands'][-1];response=Path(next(arg[1:] for arg in link if arg.startswith('@')))
        objects=shlex.split(response.read_text());actual={str((a.root/'out-module'/obj).resolve() if not Path(obj).is_absolute() else Path(obj)) for obj in objects}
        assert actual==set(r['linkedObjects'])
        for command in r['commands'][:-1]:assert '-Werror' in command and str(Path(command[command.index('-o')+1]).resolve()) in actual
        archives=json.loads((dist/'archive-bindings.json').read_text())
        assert archives==dict(inputs=r['archiveInputs'],thinMembers=r['thinArchiveMembers'],commands=r['archiveCommands'])
        for command in r['archiveCommands']:
            assert len(command)==3 and command[1]=='t' and command[0] in r['headerBindings']
            archive=Path(command[2]);assert archive.read_bytes()[:8]==b'!<thin>\n'
            scan=subprocess.run(command,cwd=a.root/'out-module',stdout=subprocess.PIPE,stderr=subprocess.PIPE);assert scan.returncode==0
            members=[]
            for name in scan.stdout.decode().splitlines():
                member=Path(name);members.append(str(member.resolve() if member.is_absolute() else (archive.parent/member).resolve()))
            assert members==r['thinArchiveMembers'][str(archive)] and all(member in r['archiveInputs'] for member in members)
        native_map=(dist/'machine-test.map').read_text(errors='replace').replace('\\','/')
        assert 'rcu-receipt.obj' in native_map and 'libqemuutil.a.p/util_rcu.c.obj' not in native_map
        assert str(ROOT/'engine/cpu/tcg/runtime-empty-receipt.inc') in manifest and str(ROOT/'engine/cpu/tcg/runtime-rcu-receipt.inc') in manifest
        runtime=next(Path(cmd[cmd.index('-c')+1]) for cmd in r['commands'][:-1] if cmd[cmd.index('-c')+1].endswith('runtime-global.c'))
        text=runtime.read_text();assert 'machine_space_before' not in text and 'machine_space_after' not in text and 'roots_test_' not in text
        assert 'LqTcgRuntimeRoots roots;' in text and 'arm-runtime-roots-progress.inc' in text
        assert str(ROOT/'engine/cpu/tcg/runtime_roots.c') in manifest and len(r['linkedObjects'])==459
        assert '-Wl,--wrap=g_ptr_array_free' in link
        if r['retireQomRoots']:
            assert 'object-terminal.obj' in native_map and 'libqom.a.p/qom_object.c.obj' not in native_map
            assert str(ROOT/'engine/integration/qemu-static/qom-root-access.inc') in manifest
        if r['sealQomInstances']:
            object_source=next(Path(cmd[cmd.index('-c')+1]) for cmd in r['commands'][:-1] if cmd[cmd.index('-c')+1].endswith('object-terminal.c'))
            object_text=object_source.read_text()
            assert 'lq_qom_instance_created(obj,type->name);' in object_text and 'lq_qom_instance_retiring(obj);' in object_text and 'lq_qom_instance_disposed(retiring);lq_qom_registry_leave();' in object_text
            assert str(ROOT/'engine/integration/qemu-static/physmem-unassigned-retire.inc') in manifest
        current=[]
        for run in r['runs']:
            assert run['passed'] and not run['timedOut'] and run['returncode'] is not None
            stage=run['runtimeFailure'];log=dist/run['log'];assert log.name==run['log']
            assert sha(log)==run['logSha256'] and log.read_text(encoding='utf-8',errors='replace').replace('\r\n','\n')==run['output'].replace('\r\n','\n')
            mmio=[tuple(map(int,row)) for row in re.findall(r'ARM instance MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)',run['output'])]
            assert mmio==([] if stage else mmio_expected)
            if control:
                assert run['returncode']!=0 and run['expectedFault']==controls[control] and controls[control] in run['output']
                current.append(dict(clock=run['clock'],failedBootstrap=stage,detected=True,expectedFault=controls[control],nativeAccepted=False));continue
            assert run['returncode']==0 and run['expectedFault'] is None and 'pending=0' in run['output']
            if stage:
                assert f'ARM integrated roots: failedBootstrap={stage} globalsRetired=1 frees=10 pinsReturned=5 ioJoins=1' in run['output']
                assert f'stage={stage} handleCleared=1 graphs=0 cpu=0 joined=1 codeFreed=1 guest=0' in run['output']
            else:
                assert 'guest=16 cpuFreed=1 graphFreed=1 instanceFreed=1 joined=1 codeFreed=1 buffers=2' in run['output']
            stats=re.search(r'ARM integrated roots: frees=10 pinsReturned=5 shutdownPosts=1 ioJoins=1 array=1 handleCleared=1 views=closed created=(\d+) disposed=(\d+) callerFiber=(\d+)',run['output'])
            assert stats and int(stats[1])==int(stats[2])>0 and int(stats[3])==int(label=='matrix-fiber')
            qom=re.search(r'ARM QOM roots: roots=(\d+) objects=(\d+) frees=(\d+) pins=3 refused unknown=refused property=refused depth=(\d+) caches=null repeat=1',run['output'])
            assert qom and int(qom[1])==(1 if r['qomPublicOnly'] else 2) and int(qom[2])==int(qom[3])==(1 if r['qomNativeTree'] else 130) and int(qom[4])==(0 if r['qomNativeTree'] else 128)
            instances=None
            if label!='baseline':
                instances=re.search(r'ARM QOM instances: created=(\d+) disposed=(\d+) live=0 retiring=0 operations=0 closed=1 static=cleared orphan=refused finalizing=refused storageFreed=1 foreign=refused repeat=1',run['output'])
                assert instances and int(instances[1])==int(instances[2])>int(qom[2])
                assert run['output'].count('QOM instance remaining: type=container identity=')==1
            else:assert 'ARM QOM instances:' not in run['output']
            current.append(dict(clock=run['clock'],guest=0 if stage else 16,mmio=mmio,globalFrees=10,pinsReturned=5,shutdownPosts=1,actualIoJoins=1,arrayReleaseCalls=1,viewsCreated=int(stats[1]),viewsDisposed=int(stats[2]),callerFiber=label=='matrix-fiber',failedBootstrap=stage,qomRoots=int(qom[1]),qomObjectsFreed=int(qom[3]),instancesClosed=bool(instances),instancesCreated=int(instances[1]) if instances else None,instancesDisposed=int(instances[2]) if instances else None,unassignedStaticCleared=bool(instances),orphanRefused=bool(instances),inFlightFreeRefused=bool(instances)))
        for name in ('prebuild-sources.json','prebuild-source-members.json','archive-bindings.json'):items[label+'/'+name]=(dist/name).read_bytes()
        for log in dist.glob('*.log'):items[label+'/'+log.name]=log.read_bytes()
        items[label+'/report.json']=report.read_bytes();proofs[label]=current
        campaigns.append(dict(name=dist.name,cases=len(r['runs']),passed=True,negative=bool(control),failureMatrix=matrix,sourceInputs=len(manifest),compilationInputs=len(r['headerBindings']),nativeInventoryChecks=r['inventoryInputsVerified'],objects=len(r['linkedObjects']),sha256=sha(report),executableSha256=r['executableSha256']))
        snapshots.append(dict(path=str(dist/'prebuild-sources.zip'),sha256=r['sourceZipSha256'],distributed=False))
    lib_path=a.root/'arm-frequency-library.json';lib=json.loads(lib_path.read_text());assert lib['passed'] and sha(lib['dll'])==lib['dllSha256']
    for path,digest in lib['sourceBindings'].items():assert sha(path)==digest,path
    for path,digest in lib['objectBindings'].items():assert sha(path)==digest,path
    assert all(json.loads((a.root/(c['name']+'.json')).read_text())['providerSha256']==lib['dllSha256'] for c in campaigns)
    items['provider.json']=lib_path.read_bytes()
    failed=a.root/'arm-qom-instances-first';report=failed.with_suffix('.json');experiment=json.loads(report.read_text());assert not experiment['passed']
    manifest=json.loads((failed/'prebuild-sources.json').read_text());members=json.loads((failed/'prebuild-source-members.json').read_text())
    with zipfile.ZipFile(failed/'prebuild-sources.zip') as archive:
        for path,digest in manifest.items():assert hashlib.sha256(archive.read(members[path])).hexdigest()==digest
    for run in experiment['runs']:
        assert not run['passed'] and not run['timedOut'] and run['returncode']!=0 and 'QOM instance remaining: type=memory-region identity=' in run['output']
    items['experiments/static-sentinel/report.json']=report.read_bytes();items['experiments/static-sentinel/prebuild-sources.json']=(failed/'prebuild-sources.json').read_bytes()
    for clock in ('legacy','rational'):items['experiments/static-sentinel/'+clock+'.log']=(failed/(clock+'.log')).read_bytes()
    for name in ('test_tcg_arm_machine.py','tcg-arm-machine-test.c','tcg-arm-runtime-roots-test.c','memory-global-space-retire.inc','memory-live-views.inc','physmem-global-regions-retire.inc','qdev-machine-cache.inc','reset-object-query.inc','sysbus-machine-retire.inc','tcg-arm-machine-retire-test.inc','reset-container-owned.c','reset-root-access.inc','tcg-arm-reset-root-test.inc','reset-legacy-count.inc','rom-reset-retire.inc','qom-root-access.inc','qom-root-retire.inc','tcg-arm-qom-roots-test.inc','qom-live-instances.inc','physmem-unassigned-retire.inc','tcg-arm-qom-instances-test.inc'):items[name if name.endswith('.py') else name+'.txt']=Path(__file__).with_name(name).read_bytes()
    for name in ('runtime_spaces.h','runtime_machine.h','runtime_reset.h','runtime_roots.h','runtime_roots.c','runtime_qom.h','runtime_qom_instances.h','runtime_physmem.h','runtime_quiescence.h','runtime-empty-receipt.inc','runtime-rcu-receipt.inc','arm-runtime-close-roots.inc','arm-runtime-roots-progress.inc'):items[name+'.txt']=(ROOT/'engine/cpu/tcg'/name).read_bytes()
    items['analyze_tcg_qom_instances.py']=own;assert Path(__file__).read_bytes()==own
    archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'x',zipfile.ZIP_DEFLATED) as z:
        for name,data in items.items():assert Path(name).suffix in ('.json','.log','.txt','.py');z.writestr(name,data)
    summary=dict(passed=True,cases=106,baselineQomCases=24,instanceClosureCases=72,failedBootstrapClosureCases=66,negativeDetections=10,scope='Private runtime tracks every central QOM initialization/finalization including unparented/embedded instances; static unassigned region is finalized without freeing its static storage. Terminal instance closure waits for orphan refs, actual in-flight frees and registry operations, then releases registry/lock and denies new/initialize. Type tables, other globals, public provider adoption, other initialization failures and restart/unload remain open',campaigns=campaigns,proofs=proofs,providerSha256=lib['dllSha256'],preserved=r['preserved'],sourceArchives=snapshots,compilationInputs=len(headers),experimentsAccepted=False,evidence=dict(path=str(archive),sha256=sha(archive),members=len(items)))
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps(dict(passed=True,cases=106,instanceClosureCases=72,failedBootstrapClosureCases=66,negativeDetections=10,compilationInputs=len(headers))))
if __name__=='__main__':main()
