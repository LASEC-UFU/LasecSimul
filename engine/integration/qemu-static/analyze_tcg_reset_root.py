"""Audit owned reset-container semantics and terminal global reset-root retirement.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,collections,hashlib,json,re,shlex,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--root',type=Path,required=True);p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    own=Path(__file__).read_bytes();items={};campaigns=[];proofs={};snapshots=[];headers=set()
    expected_mmio=[(0,1,3,250),(0,0,4,312),(2,1,3,812),(2,0,4,875)]
    controls={'reset-ignore-pin':'lq_tcg_retire_reset_root(&count)==-EBUSY && count==77','reset-ignore-entry':'lq_tcg_retire_reset_root(&count)==-EBUSY && count==77','reset-keep-array':'reset_array_releases==1','reset-keep-root':'qatomic_read(&observed_free[6])==1','reset-probe-late-reset':'!lq_reset_root_terminal','reset-ignore-rom-pin':'lq_tcg_retire_reset_root(&count)==-EBUSY && count==77','reset-keep-rom-handler':'qatomic_read(&observed_free[7])==1'}
    expected_tree=collections.Counter({(0,'lqemu-owned-arm-machine',2):1,(1,'container',1):3,(2,'System',2):1,(2,'memory-region',1):2})
    for label in ('observe','machine','reset-root','reset-ignore-pin','reset-ignore-entry','reset-keep-array','reset-keep-root','reset-probe-late-reset','reset-ignore-rom-pin','reset-keep-rom-handler'):
        dist=a.root/('arm-reset-root-final-'+label);report=dist.with_suffix('.json');r=json.loads(report.read_text())
        assert r['control']==(label if label in controls else 'normal')
        assert r['retireResetRoot']==(label=='reset-root' or label in controls)
        assert r['passed'] and len(r['runs'])==2 and {run['clock'] for run in r['runs']}=={'legacy','rational'}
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
        current=[]
        for run in r['runs']:
            assert run['passed'] and not run['timedOut'] and run['returncode'] is not None
            log=dist/(run['clock']+'.log');assert sha(log)==run['logSha256'] and log.read_text(encoding='utf-8',errors='replace').replace('\r\n','\n')==run['output'].replace('\r\n','\n')
            mmio=[tuple(map(int,row)) for row in re.findall(r'ARM instance MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)',run['output'])]
            assert mmio==expected_mmio
            if label in controls:
                assert run['returncode']!=0 and run['expectedFault']==controls[label] and controls[label] in run['output']
                current.append(dict(clock=run['clock'],detected=True,expectedFault=run['expectedFault'],nativeAccepted=False))
            else:
                assert run['returncode']==0 and run['expectedFault'] is None
                assert 'guest=16 cpuFreed=1 graphFreed=1 instanceFreed=1 joined=1 codeFreed=1 buffers=2' in run['output']
                assert 'pending=0' in run['output']
                tree=collections.Counter((int(depth),kind,int(refs)) for depth,kind,refs in re.findall(r'MACHINE_NODE depth=(\d+) type=(\S+) refs=(\d+)',run['output']))
                wanted=expected_tree.copy()
                if label in ('regions','machine','reset-root'):del wanted[(2,'memory-region',1)]
                assert tree==wanted
                assert 'MACHINE_ACCEL type=tcg-accel refs=1' in run['output'] and 'MACHINE_BUS refs=2 children=0' in run['output']
                retired=label in ('spaces','regions','machine','reset-root');assert r['retireSpaces']==retired
                if retired:
                    assert 'ARM global spaces: spaces=2 watchedViews=2 names=2 active=refused listener=refused pin=refused latePin=retained reader=RCU cache=freed repeat=1' in run['output']
                    assert 'MACHINE_AS memoryRefs=' not in run['output']
                    stats=re.search(r'ARM tracked views: created=(\d+) disposed=(\d+) live=0 closed=1 historical=refused lateHistorical=retained',run['output']);assert stats and int(stats[1])==int(stats[2]) and int(stats[1])>2
                else:assert 'MACHINE_AS memoryRefs=3 ioRefs=2 memoryListeners=0 ioListeners=0 memoryEvents=0 ioEvents=0 memoryClients=0 ioClients=0' in run['output']
                if label in ('regions','machine','reset-root'):assert 'ARM global regions: freed=2 globals=null pin=refused owner=checked repeat=1 views=closed' in run['output'] and r['retireRegions']
                if label in ('machine','reset-root'):assert r['retireMachine'] and 'ARM machine retired: objects=6 machine=1 containers=3 bus=1 accel=1 pins=6 refused children=4 refused reset=detached cache=closed repeat=1' in run['output']
                if label=='reset-root':assert r['retireResetRoot'] and '-Wl,--wrap=g_ptr_array_free' in link and 'ARM reset root: objects=2 root=1 romHandler=1 array=1 pin=refused handlerPin=refused handlerActive=refused entries=refused children=refused active=refused owner=checked order=121/12 borrowed=1 recursive=1 closed=1 repeat=1' in run['output']
                current.append(dict(regionsRetired=2 if label in ('regions','machine','reset-root') else 0,trackedViewsCreated=int(stats[1]) if retired else None,trackedViewsDisposed=int(stats[2]) if retired else None,clock=run['clock'],guest=16,mmio=mmio,spacesRetired=2 if retired else 0,watchedViewsFreed=2 if retired else 0,machineRetired=label in ('machine','reset-root'),resetRootRetired=label=='reset-root'))
        for name in ('prebuild-sources.json','prebuild-source-members.json'):items[label+'/'+name]=(dist/name).read_bytes()
        for log in dist.glob('*.log'):items[label+'/'+log.name]=log.read_bytes()
        items[label+'/report.json']=report.read_bytes();proofs[label]=current
        campaigns.append(dict(name=dist.name,cases=2,passed=True,negative=label in controls,sourceInputs=len(manifest),headers=len(r['headerBindings']),nativeInventoryChecks=r['inventoryInputsVerified'],objects=len(r['linkedObjects']),sha256=sha(report),executableSha256=r['executableSha256']))
        snapshots.append(dict(path=str(dist/'prebuild-sources.zip'),sha256=r['sourceZipSha256'],distributed=False))
    lib_path=a.root/'arm-frequency-library.json';lib=json.loads(lib_path.read_text());assert lib['passed'] and sha(lib['dll'])==lib['dllSha256']
    for path,digest in lib['sourceBindings'].items():assert sha(path)==digest,path
    for path,digest in lib['objectBindings'].items():assert sha(path)==digest,path
    assert all(json.loads((a.root/(c['name']+'.json')).read_text())['providerSha256']==lib['dllSha256'] for c in campaigns)
    items['provider.json']=lib_path.read_bytes()
    failed=a.root/'arm-reset-root-first'
    manifest=json.loads((failed/'prebuild-sources.json').read_text());members=json.loads((failed/'prebuild-source-members.json').read_text())
    with zipfile.ZipFile(failed/'prebuild-sources.zip') as archive:
        for path,digest in manifest.items():assert hashlib.sha256(archive.read(members[path])).hexdigest()==digest
    assert not failed.with_suffix('.json').exists() and b'G_DEFINE_AUTOPTR_CLEANUP_FUNC' in (failed/'build-0.log').read_bytes()
    items['experiments/header-order/prebuild-sources.json']=(failed/'prebuild-sources.json').read_bytes()
    items['experiments/header-order/build.log']=(failed/'build-0.log').read_bytes()
    failed=a.root/'arm-reset-root-second'
    manifest=json.loads((failed/'prebuild-sources.json').read_text());members=json.loads((failed/'prebuild-source-members.json').read_text())
    with zipfile.ZipFile(failed/'prebuild-sources.zip') as archive:
        for path,digest in manifest.items():assert hashlib.sha256(archive.read(members[path])).hexdigest()==digest
    assert not failed.with_suffix('.json').exists() and b'Werror=unused-value' in (failed/'build-8.log').read_bytes()
    items['experiments/interface-check/prebuild-sources.json']=(failed/'prebuild-sources.json').read_bytes()
    items['experiments/interface-check/build.log']=(failed/'build-8.log').read_bytes()
    failed=a.root/'arm-reset-root-third';report=failed.with_suffix('.json');discovery=json.loads(report.read_text())
    assert not discovery['passed'] and len(discovery['runs'])==2
    manifest=json.loads((failed/'prebuild-sources.json').read_text());members=json.loads((failed/'prebuild-source-members.json').read_text())
    with zipfile.ZipFile(failed/'prebuild-sources.zip') as archive:
        for path,digest in manifest.items():assert hashlib.sha256(archive.read(members[path])).hexdigest()==digest
    for run in discovery['runs']:
        assert run['returncode']!=0 and not run['timedOut'] and '!view.entries && !view.reset_count' in run['output']
    items['experiments/remaining-rom-handler/report.json']=report.read_bytes()
    items['experiments/remaining-rom-handler/prebuild-sources.json']=(failed/'prebuild-sources.json').read_bytes()
    for clock in ('legacy','rational'):items['experiments/remaining-rom-handler/'+clock+'.log']=(failed/(clock+'.log')).read_bytes()
    diagnostic=(a.root/'arm-reset-root-third-debug3.log').read_bytes();assert b'<rom_reset>' in diagnostic and b'legacy-reset' in diagnostic
    items['experiments/remaining-rom-handler/debug.log']=diagnostic
    for name in ('test_tcg_arm_machine.py','tcg-arm-machine-test.c','memory-global-space-retire.inc','memory-live-views.inc','physmem-global-regions-retire.inc','qdev-machine-cache.inc','reset-object-query.inc','sysbus-machine-retire.inc','tcg-arm-machine-retire-test.inc','reset-container-owned.c','reset-root-access.inc','tcg-arm-reset-root-test.inc','reset-legacy-count.inc','rom-reset-retire.inc'):items[name if name.endswith('.py') else name+'.txt']=Path(__file__).with_name(name).read_bytes()
    items['runtime_spaces.h.txt']=(ROOT/'engine/cpu/tcg/runtime_spaces.h').read_bytes();items['runtime_machine.h.txt']=(ROOT/'engine/cpu/tcg/runtime_machine.h').read_bytes();items['runtime_reset.h.txt']=(ROOT/'engine/cpu/tcg/runtime_reset.h').read_bytes();items['analyze_tcg_reset_root.py']=own
    assert Path(__file__).read_bytes()==own
    archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'x',zipfile.ZIP_DEFLATED) as z:
        for name,data in items.items():assert Path(name).suffix in ('.json','.log','.txt','.py');z.writestr(name,data)
    summary=dict(passed=True,cases=20,positiveRetirementCases=4,observationCases=2,negativeDetections=14,scope='Private native ARM owned reset-container borrowed entries, recursive reset propagation and legacy order; terminal ROM legacy-handler and reset-root QOM frees and actual GLib array-release call after machine retirement, with late reset refusal; other QOM/GLib roots/types, public provider adoption, partial bootstrap, restart/unload and licensing remain open',campaigns=campaigns,proofs=proofs,providerSha256=lib['dllSha256'],preserved=r['preserved'],sourceArchives=snapshots,headerInputs=len(headers),experimentsAccepted=False,evidence=dict(path=str(archive),sha256=sha(archive),members=len(items)))
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps(dict(passed=True,cases=20,positiveRetirementCases=4,negativeDetections=14,headerInputs=len(headers))))
if __name__=='__main__':main()
