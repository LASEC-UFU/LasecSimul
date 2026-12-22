"""Audit QOM descriptor coverage and class-property ownership before destruction.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,shlex,subprocess,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--root',type=Path,required=True);p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    own=Path(__file__).read_bytes();items={};campaigns=[];proofs={};snapshots=[];headers=set()
    controls={'types-skip-owned':'indexed && initialized && properties==6 && owned==5','types-duplicate-payload':'Duplicate QOM class payload owner'}
    for label in ('matrix','fiber','deep','baseline',*controls):
        dist=a.root/('arm-qom-types-verified-'+label);report=dist.with_suffix('.json');r=json.loads(report.read_text());negative=label in controls
        assert len(r['preserved'])==5
        assert r['passed'] and r['sealQomInstances'] and r['integrateRoots'] and r['inventoryQomTypes']==(label!='baseline')
        assert r['qomNativeTree']==(label!='deep') and r['callerFiber']==(label=='fiber') and r['failureMatrix']==(not negative)
        assert r['control']==(label if negative else 'normal') and not r['runtimeFailure']
        expected={(clock,stage) for clock in ('legacy','rational') for stage in ((0,) if negative else range(12))}
        assert len(r['runs'])==len(expected) and {(x['clock'],x['runtimeFailure']) for x in r['runs']}==expected
        manifest=json.loads((dist/'prebuild-sources.json').read_text());members=json.loads((dist/'prebuild-source-members.json').read_text())
        assert manifest==r['sourceBindings'] and sha(dist/'prebuild-sources.zip')==r['sourceZipSha256']
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            assert set(z.namelist())==set(members.values())
            for path,digest in manifest.items():assert sha(path)==digest==hashlib.sha256(z.read(members[path])).hexdigest(),path
        for group in ('objects','linkedObjects','preserved','headerBindings','archiveInputs'):
            for path,digest in r[group].items():assert sha(path)==digest,path
        headers.update(r['headerBindings'])
        for path,digest in r['headerBindings'].items():assert manifest[path]==digest
        assert r['inventoryInputsVerified']>0 and sha(dist/'machine-test.exe')==r['executableSha256']
        link=r['commands'][-1];response=Path(next(x[1:] for x in link if x.startswith('@')))
        objects=shlex.split(response.read_text());actual={str((a.root/'out-module'/x).resolve() if not Path(x).is_absolute() else Path(x)) for x in objects}
        assert actual==set(r['linkedObjects']) and len(actual)==459
        for command in r['commands'][:-1]:assert '-Werror' in command and str(Path(command[command.index('-o')+1]).resolve()) in actual
        archives=json.loads((dist/'archive-bindings.json').read_text());assert archives==dict(inputs=r['archiveInputs'],thinMembers=r['thinArchiveMembers'],commands=r['archiveCommands'])
        for command in r['archiveCommands']:
            assert len(command)==3 and command[1]=='t' and command[0] in r['headerBindings']
            archive=Path(command[2]);assert archive.read_bytes()[:8]==b'!<thin>\n'
            scan=subprocess.run(command,cwd=a.root/'out-module',stdout=subprocess.PIPE,stderr=subprocess.PIPE);assert scan.returncode==0
            actual_members=[str(Path(x).resolve() if Path(x).is_absolute() else (archive.parent/x).resolve()) for x in scan.stdout.decode().splitlines()]
            assert actual_members==r['thinArchiveMembers'][str(archive)] and all(x in r['archiveInputs'] for x in actual_members)
        native_map=(dist/'machine-test.map').read_text(errors='replace').replace('\\','/')
        assert 'object-terminal.obj' in native_map and 'libqom.a.p/qom_object.c.obj' not in native_map
        assert 'rcu-receipt.obj' in native_map and 'libqemuutil.a.p/util_rcu.c.obj' not in native_map
        runtime=next(Path(c[c.index('-c')+1]) for c in r['commands'][:-1] if c[c.index('-c')+1].endswith('runtime-global.c'))
        text=runtime.read_text();assert 'LqTcgRuntimeRoots roots;' in text and 'roots_test_' not in text and 'machine_space_before' not in text
        if label!='baseline':
            source=next(Path(c[c.index('-c')+1]) for c in r['commands'][:-1] if c[c.index('-c')+1].endswith('object-terminal.c'));text=source.read_text()
            assert 'lq_qom_type_created(ti);' in text and 'qom-type-ledger.inc' in text and text.count('lq_tcg_qom_class_payload_owned(')==(6 if label=='types-duplicate-payload' else 5)
        current=[]
        for run in r['runs']:
            log=dist/run['log'];assert log.name==run['log'] and sha(log)==run['logSha256']
            assert log.read_text(encoding='utf-8',errors='replace').replace('\r\n','\n')==run['output'].replace('\r\n','\n')
            assert run['passed'] and not run['timedOut'] and run['returncode'] is not None
            if negative:
                assert run['returncode']!=0 and run['expectedFault']==controls[label] and controls[label] in run['output']
                current.append(dict(clock=run['clock'],detected=True,nativeAccepted=False));continue
            assert run['returncode']==0 and run['expectedFault'] is None and 'pending=0' in run['output']
            stage=run['runtimeFailure'];out=run['output']
            mmio=[tuple(map(int,x)) for x in re.findall(r'ARM instance MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)',out)]
            assert mmio==([] if stage else [(0,1,3,250),(0,0,4,312),(2,1,3,812),(2,0,4,875)])
            if stage:assert f'failedBootstrap={stage} globalsRetired=1 frees=10 pinsReturned=5 ioJoins=1' in out
            else:assert 'guest=16 cpuFreed=1 graphFreed=1 instanceFreed=1 joined=1 codeFreed=1 buffers=2' in out
            views=re.search(r'views=closed created=(\d+) disposed=(\d+) callerFiber=(\d+)',out);assert views and int(views[1])==int(views[2])>0 and int(views[3])==int(label=='fiber')
            instances=re.search(r'ARM QOM instances: created=(\d+) disposed=(\d+) live=0 retiring=0 operations=0 closed=1 static=cleared orphan=refused finalizing=refused storageFreed=1 foreign=refused repeat=1',out);assert instances and int(instances[1])==int(instances[2])>0
            entry=dict(clock=run['clock'],failedBootstrap=stage,instancesDisposed=int(instances[2]),mmio=mmio)
            if label!='baseline':
                totals=re.search(r'ARM QOM types: indexed=(\d+) descriptors=(\d+) synthetic=(\d+) classes=(\d+) properties=(\d+) owned=(\d+) unclassified=(\d+) instancesClosed=1 borrowed=intact repeat=1 foreign=refused',out);assert totals
                indexed,descriptors,synthetic,classes,properties,owned,unclassified=map(int,totals.groups())
                rows=re.findall(r'QOM type: name=(\S+) parent=(\S*) indexed=([01]) initialized=([01]) size=(\d+) properties=(\d+) owned=(\d+)',out)
                assert len(rows)==descriptors and len({x[0] for x in rows})==descriptors and indexed+synthetic==descriptors
                assert sum(int(x[2]) for x in rows)==indexed and sum(int(x[3]) for x in rows)==classes
                assert sum(int(x[5]) for x in rows)==properties and sum(int(x[6]) for x in rows)==owned and 0<owned<properties and unclassified>0
                assert any(x[0]=='lqemu-type-inventory-probe' and x[2]=='1' and x[3]=='1' and x[5:] == ('6','5') for x in rows)
                assert any(x[0]=='lqemu-type-inventory-probe::resettable' and x[2]=='0' and x[3]=='1' for x in rows)
                entry.update(indexed=indexed,descriptors=descriptors,synthetic=synthetic,classes=classes,properties=properties,owned=owned,unclassified=unclassified)
            else:assert 'ARM QOM types:' not in out
            current.append(entry)
        for name in ('prebuild-sources.json','prebuild-source-members.json','archive-bindings.json'):items[label+'/'+name]=(dist/name).read_bytes()
        for log in dist.glob('*.log'):items[label+'/'+log.name]=log.read_bytes()
        items[label+'/report.json']=report.read_bytes();proofs[label]=current
        campaigns.append(dict(name=dist.name,cases=len(r['runs']),negative=negative,sourceInputs=len(manifest),compilationInputs=len(r['headerBindings']),objects=len(actual),sha256=sha(report),executableSha256=r['executableSha256']))
        snapshots.append(dict(path=str(dist/'prebuild-sources.zip'),sha256=r['sourceZipSha256'],distributed=False))
    lib_path=a.root/'arm-frequency-library.json';lib=json.loads(lib_path.read_text());assert lib['passed'] and sha(lib['dll'])==lib['dllSha256']
    for group in ('sourceBindings','objectBindings'):
        for path,digest in lib[group].items():assert sha(path)==digest
    for campaign in campaigns:assert json.loads((a.root/(campaign['name']+'.json')).read_text())['providerSha256']==lib['dllSha256']
    items['provider.json']=lib_path.read_bytes()
    # Failed development builds are retained as experiments, never accepted.
    for name in ('arm-qom-types-first','arm-qom-types-final-matrix','arm-qom-types-final-types-skip-owned','arm-qom-types-accepted-types-skip-owned'):
        dist=a.root/name
        if (dist/'prebuild-sources.json').exists():items['experiments/'+name+'/prebuild-sources.json']=(dist/'prebuild-sources.json').read_bytes()
        for build_log in dist.glob('build-*.log'):
            if build_log.stat().st_size:items['experiments/'+name+'/'+build_log.name]=build_log.read_bytes()
        driver=dist.with_name(dist.name+'-driver.log')
        if driver.exists():items['experiments/'+name+'/driver.log']=driver.read_bytes()
    for name in ('test_tcg_arm_machine.py','tcg-arm-runtime-roots-test.c','qom-type-ledger.inc','tcg-arm-qom-type-inventory-test.inc'):items[name if name.endswith('.py') else name+'.txt']=Path(__file__).with_name(name).read_bytes()
    for name in ('runtime_roots.c','runtime_roots.h','runtime_qom_types.h'):items[name+'.txt']=(ROOT/'engine/cpu/tcg'/name).read_bytes()
    items[Path(__file__).name]=own;assert Path(__file__).read_bytes()==own
    archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'x',zipfile.ZIP_DEFLATED) as z:
        for name,data in items.items():assert Path(name).suffix in ('.json','.log','.txt','.py');z.writestr(name,data)
    summary=dict(passed=True,cases=100,baselineCases=24,typeInventoryCases=72,failedBootstrapInventoryCases=66,negativeDetections=4,scope='Private ownership inventory after terminal instance-domain closure. Includes non-indexed synthetic interface descriptors and five native class-property allocation factories. Unclassified opaque payloads are preserved. No type/class destruction, public provider adoption, restart or unload acceptance.',campaigns=campaigns,proofs=proofs,providerSha256=lib['dllSha256'],preserved=r['preserved'],sourceArchives=snapshots,compilationInputs=len(headers),evidence=dict(path=str(archive),sha256=sha(archive),members=len(items)))
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps(dict(passed=True,cases=100,typeInventoryCases=72,failedBootstrapInventoryCases=66,negativeDetections=4)))
if __name__=='__main__':main()
