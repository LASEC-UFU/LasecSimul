"""Audit terminal QOM class-property destruction and borrowed payload preservation.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,shlex,subprocess,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--root',type=Path,required=True);p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    own=Path(__file__).read_bytes();items={};campaigns=[];proofs={};snapshots=[];headers=set()
    controls={'properties-ignore-unknown':'properties_unknown_refused && properties_reader_refused','properties-ignore-reader':'lq_tcg_retire_qom_properties(&value)==-EBUSY','properties-keep-tables':'properties_property_frees==properties_property_count','properties-keep-payloads':'properties_payload_frees==properties_payload_count','properties-free-borrowed':'!properties_is_borrowed(pointer)'}
    controls.update({'properties-late-'+mode:'QOM class property operation after terminal retirement' for mode in ('find','add','iterator','class-init')})
    for label in ('matrix','fiber','deep','baseline',*controls):
        dist=a.root/('arm-qom-properties-final-'+label);report=dist.with_suffix('.json');r=json.loads(report.read_text());negative=label in controls
        assert len(r['preserved'])==5
        assert r['passed'] and r['sealQomInstances'] and r['integrateRoots'] and r['inventoryQomTypes'] and r['retireQomProperties']==(label!='baseline')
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
            assert len(r['commands'])-1==19 and '-Wl,--wrap=g_hash_table_unref' in link
            for name,original in (('qdev-properties','libhwcore.a.p/hw_core_qdev-properties.c.obj'),('event-loop-base','libevent-loop-base.a.p/event-loop-base.c.obj'),('iothread','libblockdev.a.p/iothread.c.obj'),('throttle-groups','libblock.a.p/block_throttle-groups.c.obj')):
                assert name+'-terminal.obj' in native_map and original not in native_map
            source=next(Path(c[c.index('-c')+1]) for c in r['commands'][:-1] if c[c.index('-c')+1].endswith('object-terminal.c'));text=source.read_text()
            assert 'lq_qom_type_created(ti);' in text and ('property-reader-control.inc' if label=='properties-ignore-reader' else 'qom-type-ledger.inc') in text and text.count('lq_tcg_qom_class_payload_owned(')==5
            assert text.count('lq_qom_properties_admit();')==15
        current=[]
        for run in r['runs']:
            log=dist/run['log'];assert log.name==run['log'] and sha(log)==run['logSha256']
            assert log.read_text(encoding='utf-8',errors='replace').replace('\r\n','\n')==run['output'].replace('\r\n','\n')
            assert run['passed'] and not run['timedOut'] and run['returncode'] is not None
            if negative:
                assert [tuple(map(int,x)) for x in re.findall(r'ARM instance MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)',run['output'])]==[(0,1,3,250),(0,0,4,312),(2,1,3,812),(2,0,4,875)]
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
                ready=re.search(r'ARM QOM properties ready: classes=(\d+) properties=(\d+) owned=(\d+) borrowed=(\d+) unclassified=0 unknown=refused reader=refused',out)
                retired=re.search(r'ARM QOM properties: tables=(\d+) properties=(\d+) payloads=(\d+) borrowed=(\d+) defaultFreed=1 fields=null unknown=refused reader=refused foreign=refused releaseCalls=0 repeat=1',out)
                assert ready and retired and ready.groups()==retired.groups()
                tables,properties,owned,borrowed=map(int,retired.groups());assert (tables,properties,owned,borrowed)==(338,223,80,126)
                assert 'ARM QOM types:' not in out and 'QOM property unclassified:' not in out
                entry.update(classTablesReleased=tables,propertyObjectsFreed=properties,ownedPayloadsFreed=owned,borrowedPayloadsPreserved=borrowed,defaultValueFreed=True,perInstanceReleaseCalls=0,fieldsNull=True,unknownRefused=True,activeVisitorRefused=True,lateVisitorRefused=True)
            else:
                totals=re.search(r'ARM QOM types: indexed=(\d+) descriptors=(\d+) synthetic=(\d+) classes=(\d+) properties=(\d+) owned=(\d+) unclassified=(\d+) instancesClosed=1 borrowed=intact repeat=1 foreign=refused',out)
                assert totals and tuple(map(int,totals.groups()))==(171,339,168,338,222,80,125)
                assert 'ARM QOM properties:' not in out
                entry.update(typeInventoryOnly=True)
            current.append(entry)
        for name in ('prebuild-sources.json','prebuild-source-members.json','archive-bindings.json'):items[label+'/'+name]=(dist/name).read_bytes()
        for log in dist.glob('*.log'):items[label+'/'+log.name]=log.read_bytes()
        driver=dist.with_name(dist.name+'-driver.log')
        if driver.exists():items[label+'/driver.log']=driver.read_bytes()
        items[label+'/report.json']=report.read_bytes();proofs[label]=current
        campaigns.append(dict(name=dist.name,cases=len(r['runs']),negative=negative,sourceInputs=len(manifest),compilationInputs=len(r['headerBindings']),objects=len(actual),sha256=sha(report),executableSha256=r['executableSha256']))
        snapshots.append(dict(path=str(dist/'prebuild-sources.zip'),sha256=r['sourceZipSha256'],distributed=False))
    lib_path=a.root/'arm-frequency-library.json';lib=json.loads(lib_path.read_text());assert lib['passed'] and sha(lib['dll'])==lib['dllSha256']
    for group in ('sourceBindings','objectBindings'):
        for path,digest in lib[group].items():assert sha(path)==digest
    for campaign in campaigns:assert json.loads((a.root/(campaign['name']+'.json')).read_text())['providerSha256']==lib['dllSha256']
    items['provider.json']=lib_path.read_bytes()
    # Preserve the initial header error and the real unknown-parameter discovery.
    for name in ('arm-qom-properties-first','arm-qom-properties-second'):
        dist=a.root/name;manifest=json.loads((dist/'prebuild-sources.json').read_text());members=json.loads((dist/'prebuild-source-members.json').read_text())
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            for path,digest in manifest.items():assert hashlib.sha256(z.read(members[path])).hexdigest()==digest
        items['experiments/'+name+'/prebuild-sources.json']=(dist/'prebuild-sources.json').read_bytes()
        if name.endswith('first'):
            log=dist/'build-0.log';assert "unknown type name 'ObjectProperty'" in log.read_text();items['experiments/'+name+'/build-0.log']=log.read_bytes()
        else:
            report=dist.with_suffix('.json');experiment=json.loads(report.read_text());assert not experiment['passed']
            for run in experiment['runs']:
                assert not run['passed'] and not run['timedOut'] and run['returncode']!=0
                names=re.findall(r'QOM property unclassified: class=(\S+)',run['output'])
                assert len(names)==26 and names.count('throttle-group')==19 and names.count('iothread')==3 and names.count('event-loop-base')==3
                items['experiments/'+name+'/'+run['log']]=(dist/run['log']).read_bytes()
            items['experiments/'+name+'/report.json']=report.read_bytes()
    for name in ('test_tcg_arm_machine.py','tcg-arm-runtime-roots-test.c','qom-type-ledger.inc','tcg-arm-qom-type-inventory-test.inc','qom-class-properties-retire.inc','tcg-arm-qom-properties-test.inc'):items[name if name.endswith('.py') else name+'.txt']=Path(__file__).with_name(name).read_bytes()
    for name in ('runtime_roots.c','runtime_roots.h','runtime_qom_types.h'):items[name+'.txt']=(ROOT/'engine/cpu/tcg'/name).read_bytes()
    items[Path(__file__).name]=own;assert Path(__file__).read_bytes()==own
    archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'x',zipfile.ZIP_DEFLATED) as z:
        for name,data in items.items():assert Path(name).suffix in ('.json','.log','.txt','.py');z.writestr(name,data)
    summary=dict(passed=True,cases=114,baselineCases=24,propertyRetirementCases=72,failedBootstrapRetirementCases=66,negativeDetections=18,scope='Private terminal class-property retirement after instance admission closes and readers/mutations quiesce. Destroys native property metadata/default values, explicitly owned wrappers and ownership ledgers; preserves borrowed static/parameter payloads and denies late class-property APIs, iterator use and class initialization. Class/type descriptors, class-specific allocations, other globals, public provider adoption and restart/unload remain open.',campaigns=campaigns,proofs=proofs,providerSha256=lib['dllSha256'],preserved=r['preserved'],sourceArchives=snapshots,compilationInputs=len(headers),experimentsAccepted=False,evidence=dict(path=str(archive),sha256=sha(archive),members=len(items)))
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps(dict(passed=True,cases=114,propertyRetirementCases=72,failedBootstrapRetirementCases=66,negativeDetections=18)))
if __name__=='__main__':main()
