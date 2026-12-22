"""Audit actual resumable runtime close, IO join and terminal root sequencing.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,shlex,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--root',type=Path,required=True);p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    own=Path(__file__).read_bytes();items={};campaigns=[];proofs={};snapshots=[];headers=set()
    mmio_expected=[(0,1,3,250),(0,0,4,312),(2,1,3,812),(2,0,4,875)]
    controls={'roots-skip-prepare':'!lq_tcg_runtime_closing()','roots-skip-finish':'!current_machine && !get_system_memory() && !get_system_io() && lq_tcg_reset_root_closed()','roots-repost-shutdown':'!r->roots.io_joined'}
    for label in ('baseline','integrated','fiber','failure-1','failure-11',*controls):
        dist=a.root/('arm-integrated-roots-final-'+label);report=dist.with_suffix('.json');r=json.loads(report.read_text())
        failure=int(label.split('-')[1]) if label.startswith('failure-') else 0
        assert r['passed'] and r['integrateRoots']==(label!='baseline') and r['callerFiber']==(label=='fiber') and r['runtimeFailure']==failure
        assert r['control']==(label if label in controls else 'normal') and len(r['runs'])==2 and {run['clock'] for run in r['runs']}=={'legacy','rational'}
        manifest=json.loads((dist/'prebuild-sources.json').read_text());members=json.loads((dist/'prebuild-source-members.json').read_text())
        assert manifest==r['sourceBindings'] and sha(dist/'prebuild-sources.zip')==r['sourceZipSha256']
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            assert set(z.namelist())==set(members.values())
            for path,digest in manifest.items():assert sha(path)==digest==hashlib.sha256(z.read(members[path])).hexdigest(),path
        for group in ('objects','linkedObjects','preserved','headerBindings'):
            for path,digest in r[group].items():assert sha(path)==digest,path
        headers.update(r['headerBindings']);assert r['inventoryInputsVerified']>0
        for path,digest in r['headerBindings'].items():assert manifest[path]==digest
        exe=dist/'machine-test.exe';assert sha(exe)==r['executableSha256']
        link=r['commands'][-1];response=Path(next(arg[1:] for arg in link if arg.startswith('@')))
        objects=shlex.split(response.read_text());actual={str((a.root/'out-module'/obj).resolve() if not Path(obj).is_absolute() else Path(obj)) for obj in objects}
        assert actual==set(r['linkedObjects'])
        for command in r['commands'][:-1]:assert '-Werror' in command and str(Path(command[command.index('-o')+1]).resolve()) in actual
        if r['integrateRoots']:
            runtime=next(Path(cmd[cmd.index('-c')+1]) for cmd in r['commands'][:-1] if cmd[cmd.index('-c')+1].endswith('runtime-global.c'))
            text=runtime.read_text();assert 'machine_space_before' not in text and 'machine_space_after' not in text and 'roots_test_' not in text
            assert 'LqTcgRuntimeRoots roots;' in text and 'arm-runtime-roots-progress.inc' in text
            assert str(ROOT/'engine/cpu/tcg/runtime_roots.c') in manifest and len(r['linkedObjects'])==458
            assert '-Wl,--wrap=g_ptr_array_free' in link
        else:assert len(r['linkedObjects'])==457
        current=[]
        for run in r['runs']:
            assert run['passed'] and not run['timedOut'] and run['returncode'] is not None
            log=dist/(run['clock']+'.log');assert sha(log)==run['logSha256'] and log.read_text(encoding='utf-8',errors='replace').replace('\r\n','\n')==run['output'].replace('\r\n','\n')
            mmio=[tuple(map(int,row)) for row in re.findall(r'ARM instance MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)',run['output'])]
            assert mmio==([] if failure else mmio_expected)
            if label in controls:
                assert run['returncode']!=0 and run['expectedFault']==controls[label] and controls[label] in run['output']
                current.append(dict(clock=run['clock'],detected=True,expectedFault=controls[label],nativeAccepted=False));continue
            assert run['returncode']==0 and run['expectedFault'] is None and 'pending=0' in run['output']
            if failure:
                assert f'ARM integrated roots: failedBootstrap={failure} legacyClose=preserved globalsRetired=0 ioJoins=1' in run['output']
                assert f'stage={failure} handleCleared=1 graphs=0 cpu=0 joined=1 codeFreed=1 guest=0' in run['output']
                current.append(dict(clock=run['clock'],failedBootstrap=failure,legacyClosePreserved=True,globalRetirementAccepted=False,guest=0));continue
            assert 'guest=16 cpuFreed=1 graphFreed=1 instanceFreed=1 joined=1 codeFreed=1 buffers=2' in run['output']
            if label=='baseline':
                assert 'ARM reset root: objects=2 root=1 romHandler=1 array=1 pin=refused handlerPin=refused handlerActive=refused entries=refused children=refused active=refused owner=checked order=121/12 borrowed=1 recursive=1 closed=1 repeat=1' in run['output']
                current.append(dict(clock=run['clock'],baselineStandalone=True,guest=16,mmio=mmio));continue
            stats=re.search(r'ARM integrated roots: frees=10 pinsReturned=5 shutdownPosts=1 ioJoins=1 array=1 handleCleared=1 views=closed created=(\d+) disposed=(\d+) callerFiber=(\d+)',run['output'])
            assert stats and int(stats[1])==int(stats[2])>0 and int(stats[3])==int(label=='fiber')
            current.append(dict(clock=run['clock'],guest=16,mmio=mmio,globalFrees=10,pinsReturned=5,shutdownPosts=1,actualIoJoins=1,arrayReleaseCalls=1,viewsCreated=int(stats[1]),viewsDisposed=int(stats[2]),callerFiber=label=='fiber'))
        for name in ('prebuild-sources.json','prebuild-source-members.json'):items[label+'/'+name]=(dist/name).read_bytes()
        for log in dist.glob('*.log'):items[label+'/'+log.name]=log.read_bytes()
        items[label+'/report.json']=report.read_bytes();proofs[label]=current
        campaigns.append(dict(name=dist.name,cases=2,passed=True,negative=label in controls,failedBootstrapCompatibility=bool(failure),sourceInputs=len(manifest),compilationInputs=len(r['headerBindings']),nativeInventoryChecks=r['inventoryInputsVerified'],objects=len(r['linkedObjects']),sha256=sha(report),executableSha256=r['executableSha256']))
        snapshots.append(dict(path=str(dist/'prebuild-sources.zip'),sha256=r['sourceZipSha256'],distributed=False))
    lib_path=a.root/'arm-frequency-library.json';lib=json.loads(lib_path.read_text());assert lib['passed'] and sha(lib['dll'])==lib['dllSha256']
    for path,digest in lib['sourceBindings'].items():assert sha(path)==digest,path
    for path,digest in lib['objectBindings'].items():assert sha(path)==digest,path
    assert all(json.loads((a.root/(c['name']+'.json')).read_text())['providerSha256']==lib['dllSha256'] for c in campaigns)
    items['provider.json']=lib_path.read_bytes()
    failed=a.root/'arm-integrated-roots-first'
    manifest=json.loads((failed/'prebuild-sources.json').read_text());members=json.loads((failed/'prebuild-source-members.json').read_text())
    with zipfile.ZipFile(failed/'prebuild-sources.zip') as archive:
        for path,digest in manifest.items():assert hashlib.sha256(archive.read(members[path])).hexdigest()==digest
    assert not failed.with_suffix('.json').exists() and b'missing terminating' in (failed/'build-0.log').read_bytes()
    items['experiments/fixture-build/prebuild-sources.json']=(failed/'prebuild-sources.json').read_bytes();items['experiments/fixture-build/build.log']=(failed/'build-0.log').read_bytes()
    for name in ('test_tcg_arm_machine.py','tcg-arm-machine-test.c','tcg-arm-runtime-roots-test.c','memory-global-space-retire.inc','memory-live-views.inc','physmem-global-regions-retire.inc','qdev-machine-cache.inc','reset-object-query.inc','sysbus-machine-retire.inc','tcg-arm-machine-retire-test.inc','reset-container-owned.c','reset-root-access.inc','tcg-arm-reset-root-test.inc','reset-legacy-count.inc','rom-reset-retire.inc'):items[name if name.endswith('.py') else name+'.txt']=Path(__file__).with_name(name).read_bytes()
    for name in ('runtime_spaces.h','runtime_machine.h','runtime_reset.h','runtime_roots.h','runtime_roots.c','arm-runtime-close-roots.inc','arm-runtime-roots-progress.inc'):items[name+'.txt']=(ROOT/'engine/cpu/tcg'/name).read_bytes()
    items['analyze_tcg_integrated_roots.py']=own;assert Path(__file__).read_bytes()==own
    archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'x',zipfile.ZIP_DEFLATED) as z:
        for name,data in items.items():assert Path(name).suffix in ('.json','.log','.txt','.py');z.writestr(name,data)
    summary=dict(passed=True,cases=16,standaloneBaselineCases=2,integratedRetirementCases=4,failedBootstrapCompatibilityCases=4,negativeDetections=6,scope='Private runtime close owns root sequencing without fixture callbacks; retained external pins exercise retries after IO join, including a caller already in a fiber. Failed bootstrap stages 1 and 11 preserve prior close and do not accept global-root retirement. Other roots/types, public provider adoption, full partial-bootstrap retirement and restart/unload remain open',campaigns=campaigns,proofs=proofs,providerSha256=lib['dllSha256'],preserved=r['preserved'],sourceArchives=snapshots,compilationInputs=len(headers),experimentsAccepted=False,evidence=dict(path=str(archive),sha256=sha(archive),members=len(items)))
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps(dict(passed=True,cases=16,integratedRetirementCases=4,failedBootstrapCompatibilityCases=4,negativeDetections=6,compilationInputs=len(headers))))
if __name__=='__main__':main()
