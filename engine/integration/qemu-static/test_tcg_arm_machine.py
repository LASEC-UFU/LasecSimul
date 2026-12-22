"""Inspect/retire global machine roots using immutable accepted native objects.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,os,re,shlex,shutil,subprocess,time,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('library','candidate','build','inventory','preserved','dist','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--retire-spaces',action='store_true')
    p.add_argument('--retire-regions',action='store_true')
    p.add_argument('--retire-machine',action='store_true')
    p.add_argument('--retire-reset-root',action='store_true')
    p.add_argument('--integrate-roots',action='store_true')
    p.add_argument('--retire-qom-roots',action='store_true')
    p.add_argument('--seal-qom-instances',action='store_true')
    p.add_argument('--inventory-qom-types',action='store_true')
    p.add_argument('--retire-qom-properties',action='store_true')
    p.add_argument('--qom-public-only',action='store_true')
    p.add_argument('--qom-native-tree',action='store_true')
    p.add_argument('--caller-fiber',action='store_true')
    p.add_argument('--runtime-failure',type=int,default=0)
    p.add_argument('--failure-matrix',action='store_true')
    p.add_argument('--control',choices=('normal','properties-ignore-unknown','properties-ignore-reader','properties-keep-tables','properties-keep-payloads','properties-free-borrowed','properties-late-find','properties-late-add','properties-late-iterator','properties-late-class-init','types-skip-owned','types-duplicate-payload','ignore-pin','skip-grace','keep-empty','ignore-history','ignore-late-history','region-ignore-pin','region-keep-storage','machine-ignore-pin','machine-keep-reset','machine-keep-cache','machine-native-unparent','machine-probe-bus-getter','machine-probe-cache-getter','reset-ignore-pin','reset-ignore-entry','reset-keep-array','reset-keep-root','reset-probe-late-reset','reset-ignore-rom-pin','reset-keep-rom-handler','roots-skip-prepare','roots-skip-finish','roots-repost-shutdown','qom-ignore-pin','qom-keep-roots','qom-keep-cache','qom-probe-public','qom-probe-internal','qom-ignore-type','qom-ignore-property','instances-ignore-live','instances-ignore-retiring','instances-skip-unassigned','instances-late-new','instances-late-initialize'),default='normal')
    a=p.parse_args();assert not a.control.startswith("properties-") or a.retire_qom_properties;a.inventory_qom_types=a.inventory_qom_types or a.retire_qom_properties;assert not a.control.startswith("types-") or a.inventory_qom_types;a.seal_qom_instances=a.seal_qom_instances or a.inventory_qom_types;assert not a.control.startswith('instances-') or a.seal_qom_instances;a.retire_qom_roots=a.retire_qom_roots or a.seal_qom_instances;a.qom_public_only=a.qom_public_only or a.qom_native_tree;a.integrate_roots=a.integrate_roots or a.retire_qom_roots;assert not (a.qom_public_only or a.control.startswith('qom-')) or a.retire_qom_roots;assert not a.failure_matrix or (a.integrate_roots and not a.runtime_failure and a.control=='normal');assert 0<=a.runtime_failure<=11;assert a.integrate_roots or not (a.caller_fiber or a.runtime_failure or a.control.startswith('roots-'));a.retire_reset_root=a.retire_reset_root or a.integrate_roots;assert not a.control.startswith('reset-') or a.retire_reset_root;a.retire_machine=a.retire_machine or a.retire_reset_root;assert not a.control.startswith('machine-') or a.retire_machine;a.retire_regions=a.retire_regions or a.retire_machine;assert not a.control.startswith('region-') or a.retire_regions;a.retire_spaces=a.retire_spaces or a.retire_regions;assert a.retire_spaces or a.control=='normal'
    lib=json.loads(a.library.read_text());candidate=json.loads(a.candidate.read_text());assert lib['passed'] and candidate['passed']
    assert sha(a.candidate)==lib['sourceCandidateSha256'] and sha(lib['dll'])==lib['dllSha256']
    for path,digest in lib['sourceBindings'].items():assert sha(path)==digest,path
    for path,digest in lib['objectBindings'].items():assert sha(path)==digest,path
    protected={x['path']:x['sha256'] for x in json.loads(a.preserved.read_text())}
    for path,digest in protected.items():assert sha(path)==digest,path
    assert sha(a.inventory)==candidate['inventorySha256']
    dist=a.dist.resolve();dist.mkdir(parents=True,exist_ok=False)
    fixture=Path(__file__).with_name('tcg-arm-runtime-roots-test.c' if a.integrate_roots else 'tcg-arm-machine-test.c');obj=dist/'machine-test.obj'
    command=list(candidate['commands'][0])
    for flag,value in (('-c',str(fixture.resolve())),('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))):command[command.index(flag)+1]=value
    command[1:1]=['-DLQ_QOM_PROPERTIES='+str(int(a.retire_qom_properties)),*['-DLQ_PROPERTIES_LATE_'+mode.upper().replace('-','_')+'='+str(int(a.control=='properties-late-'+mode)) for mode in ('find','add','iterator','class-init')],'-DLQ_QOM_TYPES='+str(int(a.inventory_qom_types)),'-DLQ_INSTANCES_LATE_NEW='+str(int(a.control=='instances-late-new')),'-DLQ_INSTANCES_LATE_INITIALIZE='+str(int(a.control=='instances-late-initialize')),'-DLQ_QOM_INSTANCES='+str(int(a.seal_qom_instances)),'-DLQ_QOM_NATIVE_TREE='+str(int(a.qom_native_tree)),'-DLQ_QOM_ROOT_RETIRE='+str(int(a.retire_qom_roots)),'-DLQ_QOM_PUBLIC_ONLY='+str(int(a.qom_public_only)),'-DLQ_QOM_PROBE_PUBLIC='+str(int(a.control=='qom-probe-public')),'-DLQ_QOM_PROBE_INTERNAL='+str(int(a.control=='qom-probe-internal')),'-DLQ_ROOTS_CALLER_FIBER='+str(int(a.caller_fiber)),'-I'+str(Path(__file__).parent.resolve()),'-DLQ_SPACE_RETIRE='+str(int(a.retire_spaces)),'-DLQ_REGION_RETIRE='+str(int(a.retire_regions)),'-DLQ_MACHINE_RETIRE='+str(int(a.retire_machine)),'-DLQ_RESET_ROOT_RETIRE='+str(int(a.retire_reset_root)),'-DLQ_PROBE_LATE_RESET='+str(int(a.control=='reset-probe-late-reset')),'-DLQ_PROBE_BUS_GETTER='+str(int(a.control=='machine-probe-bus-getter')),'-DLQ_PROBE_CACHE_GETTER='+str(int(a.control=='machine-probe-cache-getter'))]
    old_fixture=candidate['commands'][0][candidate['commands'][0].index('-o')+1]
    rsp=Path(next(s[1:] for s in candidate['linkCommand'] if s.startswith('@')))
    objects=shlex.split(rsp.read_text());assert objects.count(old_fixture)==1;objects[objects.index(old_fixture)]=str(obj)
    baseline={str((a.build/path).resolve() if not Path(path).is_absolute() else Path(path)):sha(a.build/path if not Path(path).is_absolute() else path) for path in objects if path!=str(obj)}
    extra_commands=[];extra_paths=[];inventory=json.loads(a.inventory.read_text())
    native_record=inventory['sources']['system/memory.c'];entries=json.loads((a.build/'compile_commands.json').read_text())
    native_row=next(row for row in entries if row.get('output','').replace('\\','/')==native_record['objects'][0])
    native_root=(Path(native_row['directory'])/native_row['file']).resolve().parents[1]
    if a.retire_spaces:
        own=ROOT/'engine/cpu/tcg';glue=Path(__file__).with_name('memory-global-space-retire.inc');header=own/'runtime_spaces.h'
        original_glue=glue
        if a.control!='normal' and not a.control.startswith(('region-','machine-','reset-','roots-','qom-','instances-','types-','properties-')):
            text=glue.read_text();before,after={
                'ignore-pin':('qatomic_load_acquire(&io->ref)==2','true /* deliberately ignore external pin */'),
                'skip-grace':('if(!qatomic_load_acquire(&state->spaces_done))','if(false /* deliberately skip AS/view grace */)'),
                'keep-empty':('call_rcu(empty,lqemu_view_retire,rcu);','/* deliberately retain rootless FlatView */'),
                'ignore-history':('lq_global_views_only(memory,io) &&','/* deliberately ignore historical views */'),
                'ignore-late-history':('!lq_global_views_only(lqemu_empty_view,NULL) ||','/* deliberately drop late historical guard */'),
            }[a.control]
            assert text.count(before)==1;glue=dist/'space-control.inc';glue.write_text(text.replace(before,after))
        old_core=Path(__file__).with_name('tcg-arm-core-test.c');old_test=Path(__file__).with_name('tcg-arm-runtime-test.inc')
        test_copy=dist/'runtime-test.inc';test_text=old_test.read_text()
        probe_anchor='LqTcgArmRuntime *r=opaque;instance=in;core=lq_tcg_arm_instance_core(in);'
        assert test_text.count(probe_anchor)==1
        test_text=test_text.replace(probe_anchor,probe_anchor+('\n    roots_test_setup(r);' if a.integrate_roots else '\n    machine_spaces_live();'))
        if a.integrate_roots:
            failure_anchor='CHECK(lq_tcg_arm_runtime_start(r)==-EIO && !empty_fault && !bql_locked());'
            assert test_text.count(failure_anchor)==1;test_text=test_text.replace(failure_anchor,failure_anchor+'\n        roots_test_setup(r);')
            close_anchor='status=lq_tcg_arm_runtime_close(&r);if(!status)break;';assert test_text.count(close_anchor)==2
            test_text=test_text.replace(close_anchor,'status=lq_tcg_arm_runtime_close(&r);roots_test_retry(r,status);if(!status)break;')
        test_copy.write_text(test_text)
        core_copy=dist/'core-test.c';core_text=old_core.read_text();test_include='#include "tcg-arm-runtime-test.inc"'
        assert core_text.count(test_include)==1;core_copy.write_text(core_text.replace(test_include,'#include "'+test_copy.as_posix()+'"'))
        fixture_copy=dist/'machine-test.c';fixture_copy.write_text(fixture.read_text().replace('#include "tcg-arm-core-test.c"','#include "'+core_copy.as_posix()+'"'))
        command[command.index('-c')+1]=str(fixture_copy)
        inventory=json.loads(a.inventory.read_text());record=inventory['sources']['system/memory.c'];assert len(record['objects'])==1
        entries=json.loads((a.build/'compile_commands.json').read_text());row=next(r for r in entries if r.get('output','').replace('\\','/')==record['objects'][0])
        memory_source=(Path(row['directory'])/row['file']).resolve();assert sha(memory_source)==record['sha256']
        tracker=Path(__file__).with_name('memory-live-views.inc')
        view_source=memory_source.with_name('lqemu-memory-view.inc');assert view_source.is_file()
        view_copy=dist/'tracked-view.inc';view_text=view_source.read_text()
        for before,after in (('trace_flatview_new(result, root);','trace_flatview_new(result, root);\n    lq_global_view_created(result);'),('g_free(view);','lq_global_view_disposed(view);\n    g_free(view);')):
            assert view_text.count(before)==1;view_text=view_text.replace(before,after)
        view_copy.write_text(view_text)
        memory_text=memory_source.read_text();include='#include "lqemu-memory-view.inc"';assert memory_text.count(include)==1
        memory_text=memory_text.replace(include,'#include "'+view_copy.as_posix()+'"')
        memory_copy=dist/'memory-global.c';memory_copy.write_text('#include "'+tracker.resolve().as_posix()+'"\n'+memory_text+'\n#include "'+glue.resolve().as_posix()+'"\n')
        memory_obj=dist/'memory-global.obj';memory_command=list(row.get('arguments') or shlex.split(row['command']))
        for flag,value in (('-c',str(memory_copy)),('-o',str(memory_obj)),('-MF',str(memory_obj)+'.d'),('-MQ',str(memory_obj))):memory_command[memory_command.index(flag)+1]=value
        memory_command[1:1]=['-I'+str(own.resolve()),'-iquote',str(memory_source.parent)]
        assert objects.count(record['objects'][0])==1;objects[objects.index(record['objects'][0])]=str(memory_obj)
        runtime_source=own/'arm_runtime.c';runtime_copy=dist/'runtime-global.c';runtime_text=runtime_source.read_text()
        runtime_anchor='qemu_sem_post(&r->shutdown_request);qemu_sem_wait(&r->shutdown_ready);'
        assert runtime_text.count(runtime_anchor)==1
        if a.integrate_roots:
            close_glue=own/'arm-runtime-close-roots.inc';close_original=close_glue
            if a.control.startswith('roots-'):
                before,after={'roots-skip-prepare':('int roots_status=lq_tcg_runtime_roots_prepare(&r->roots);','int roots_status=0;'),'roots-skip-finish':('roots_status=lq_tcg_runtime_roots_finish(&r->roots);','roots_status=0;'),'roots-repost-shutdown':('if(!r->roots.shutdown_complete){','if(true /* deliberately repost after IO join */){')}[a.control]
                text=close_glue.read_text();assert text.count(before)==1;close_glue=dist/'runtime-close-control.inc';close_glue.write_text(text.replace(before,after))
            field='int status,shutdown_status;';assert runtime_text.count(field)==1
            runtime_text=runtime_text.replace(field,field+'\n    LqTcgRuntimeRoots roots;')
            close_block=runtime_anchor+'\n        if(r->shutdown_status)return r->shutdown_status;\n        qemu_thread_join(&r->io);active_runtime=NULL;'
            assert runtime_text.count(close_block)==1
            runtime_text=runtime_text.replace(close_block,'#include "'+close_glue.resolve().as_posix()+'"')
            progress=own/'arm-runtime-roots-progress.inc'
            runtime_copy.write_text('#include "runtime_roots.h"\n'+runtime_text+'\n#include "'+progress.resolve().as_posix()+'"\n')
        else:
            runtime_copy.write_text('#include "runtime_spaces.h"\nextern void machine_space_before(void);\nextern void machine_space_after(int,const LqTcgGlobalSpaces *);\n'+runtime_text.replace(runtime_anchor,'''bql_lock();machine_space_before();
            LqTcgGlobalSpaces spaces={0};int spaces_status=lq_tcg_retire_global_spaces(&spaces);
            bql_unlock();machine_space_after(spaces_status,&spaces);if(spaces_status)return spaces_status;
            '''+runtime_anchor))
        runtime_command=list(next(c for c in candidate['commands'] if c[c.index('-c')+1].endswith('arm_runtime.c')))
        runtime_old=runtime_command[runtime_command.index('-o')+1];runtime_obj=dist/'runtime-global.obj'
        for flag,value in (('-c',str(runtime_copy)),('-o',str(runtime_obj)),('-MF',str(runtime_obj)+'.d'),('-MQ',str(runtime_obj))):runtime_command[runtime_command.index(flag)+1]=value
        assert objects.count(runtime_old)==1;objects[objects.index(runtime_old)]=str(runtime_obj)
        extra_commands=[memory_command,runtime_command]
        extra_paths=[tracker,view_source,view_copy,original_glue,glue,header,old_core,old_test,test_copy,core_copy,fixture_copy,memory_source,memory_copy,runtime_source,runtime_copy]
        if a.integrate_roots:
            roots_source=own/'runtime_roots.c';roots_obj=dist/'runtime-roots.obj';roots_command=list(runtime_command)
            roots_original=roots_source
            if a.control=='instances-skip-unassigned':
                before='status=lq_tcg_retire_unassigned_region(&state->unassigned);';text=roots_source.read_text();assert text.count(before)==1
                roots_source=dist/'roots-instance-control.c';roots_source.write_text(text.replace(before,'status=0; /* deliberately retain static sentinel */'))
            for flag,value in (('-c',str(roots_source.resolve())),('-o',str(roots_obj)),('-MF',str(roots_obj)+'.d'),('-MQ',str(roots_obj))):roots_command[roots_command.index(flag)+1]=value
            roots_command[1:1]=['-DLQ_TCG_RETIRE_QOM_PROPERTIES='+str(int(a.retire_qom_properties)),'-DLQ_TCG_INVENTORY_QOM_TYPES='+str(int(a.inventory_qom_types)),'-DLQ_TCG_SEAL_QOM_INSTANCES='+str(int(a.seal_qom_instances)),'-DLQ_TCG_RETIRE_QOM_ROOTS='+str(int(a.retire_qom_roots))]
            extra_commands.append(roots_command);objects.append(str(roots_obj))
            extra_paths.extend([roots_original,roots_source,own/'runtime_roots.h',close_original,close_glue,progress])
        rr_command=list(next(c for c in candidate['commands'] if c[c.index('-c')+1].endswith('rr-empty-composed.c')))
        rr_source=Path(rr_command[rr_command.index('-c')+1]);rr_old=rr_command[rr_command.index('-o')+1]
        rr_copy=dist/'rr-receipt.c';rr_obj=dist/'rr-receipt.obj';rr_glue=own/'runtime-empty-receipt.inc'
        rr_copy.write_text(rr_source.read_text()+'\n#include "'+rr_glue.resolve().as_posix()+'"\n')
        for flag,value in (('-c',str(rr_copy)),('-o',str(rr_obj)),('-MF',str(rr_obj)+'.d'),('-MQ',str(rr_obj))):rr_command[rr_command.index(flag)+1]=value
        rr_command[1:1]=['-I'+str(own.resolve())]
        assert objects.count(rr_old)==1;objects[objects.index(rr_old)]=str(rr_obj)
        record=inventory['sources']['util/rcu.c'];assert len(record['objects'])==1
        row=next(r for r in entries if r.get('output','').replace('\\','/')==record['objects'][0])
        rcu_source=(Path(row['directory'])/row['file']).resolve();assert sha(rcu_source)==record['sha256']
        rcu_copy=dist/'rcu-receipt.c';rcu_obj=dist/'rcu-receipt.obj';rcu_glue=own/'runtime-rcu-receipt.inc'
        rcu_copy.write_text(rcu_source.read_text()+'\n#include "'+rcu_glue.resolve().as_posix()+'"\n')
        rcu_command=list(row.get('arguments') or shlex.split(row['command']))
        for flag,value in (('-c',str(rcu_copy)),('-o',str(rcu_obj)),('-MF',str(rcu_obj)+'.d'),('-MQ',str(rcu_obj))):rcu_command[rcu_command.index(flag)+1]=value
        rcu_command[1:1]=['-I'+str(own.resolve()),'-iquote',str(rcu_source.parent)]
        assert not objects.count(record['objects'][0]) and 'libqemuutil.a' in candidate['linkCommand'];objects.append(str(rcu_obj))
        extra_commands.extend([rr_command,rcu_command]);extra_paths.extend([rr_source,rr_copy,rr_glue,rcu_source,rcu_copy,rcu_glue,own/'runtime_quiescence.h'])
    if a.retire_regions:
        region_glue=Path(__file__).with_name('physmem-global-regions-retire.inc');region_original=region_glue
        if a.control.startswith('region-'):
            before,after={'region-ignore-pin':('qatomic_load_acquire(&OBJECT(region)->ref)==1','true /* deliberately ignore QOM pin */'),'region-keep-storage':('g_free(memory);g_free(io);','/* deliberately leak both caller-owned buffers */')}[a.control]
            text=region_glue.read_text();assert text.count(before)==1;region_glue=dist/'region-control.inc';region_glue.write_text(text.replace(before,after))
        phys_command=list(next(c for c in candidate['commands'] if c[c.index('-c')+1].endswith('physmem-composed.c')))
        phys_original=Path(phys_command[phys_command.index('-c')+1]);phys_old=phys_command[phys_command.index('-o')+1]
        phys_copy=dist/'physmem-regions.c';phys_obj=dist/'physmem-regions.obj'
        phys_text=phys_original.read_text()+'\n#include "'+region_glue.resolve().as_posix()+'"\n'
        if a.seal_qom_instances:
            unassigned_glue=Path(__file__).with_name('physmem-unassigned-retire.inc');extra_paths.extend([unassigned_glue,own/'runtime_physmem.h'])
            phys_text+='\n#include "'+unassigned_glue.resolve().as_posix()+'"\n'
        phys_copy.write_text(phys_text)
        for flag,value in (('-c',str(phys_copy)),('-o',str(phys_obj)),('-MF',str(phys_obj)+'.d'),('-MQ',str(phys_obj))):phys_command[phys_command.index(flag)+1]=value
        assert objects.count(phys_old)==1;objects[objects.index(phys_old)]=str(phys_obj)
        extra_commands.append(phys_command);extra_paths.extend([region_original,region_glue,phys_original,phys_copy])
    if a.retire_machine:
        private=Path(__file__).parent
        def replace_native(key,transform):
            record=inventory['sources'][key];assert len(record['objects'])==1
            row=next(r for r in entries if r.get('output','').replace('\\','/')==record['objects'][0])
            source=(Path(row['directory'])/row['file']).resolve();assert sha(source)==record['sha256']
            copy=dist/(Path(key).stem+'-terminal.c');copy.write_text(transform(source.read_text()))
            obj=copy.with_suffix('.obj');cmd=list(row.get('arguments') or shlex.split(row['command']))
            for flag,value in (('-c',str(copy)),('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))):cmd[cmd.index(flag)+1]=value
            cmd[1:1]=['-I'+str(own.resolve()),'-iquote',str(source.parent)]
            assert objects.count(record['objects'][0])==1;objects[objects.index(record['objects'][0])]=str(obj)
            extra_commands.append(cmd);extra_paths.extend([source,copy])
        def include(name):
            path=private/name;extra_paths.append(path)
            if name=='qom-type-ledger.inc' and a.control=='properties-ignore-reader':
                text=path.read_text();before=' || enumerating_types';assert text.count(before)==1;path=dist/'property-reader-control.inc';path.write_text(text.replace(before,''));extra_paths.append(path)
            if name=='qom-class-properties-retire.inc' and a.control in ('properties-ignore-unknown','properties-keep-tables','properties-keep-payloads','properties-free-borrowed'):
                before,after={'properties-ignore-unknown':('if(value.unclassified_payloads)return -EBUSY;','/* deliberately retire unknown payloads */'),'properties-keep-tables':('g_hash_table_unref(table);','/* deliberately keep property tables */ (void)table;'),'properties-keep-payloads':('g_free(record->allocation);','/* deliberately keep owned payloads */'),'properties-free-borrowed':('))g_free(record);',')){g_free(record->payload);g_free(record);}')}[a.control]
                text=path.read_text();assert text.count(before)==1;path=dist/'property-disposal-control.inc';path.write_text(text.replace(before,after));extra_paths.append(path)
            if name=='sysbus-machine-retire.inc' and a.control in ('machine-ignore-pin','machine-keep-reset','machine-keep-cache'):
                before,after={'machine-ignore-pin':('qatomic_read(&object->ref)!=2','false /* deliberately ignore machine pin */'),'machine-keep-reset':('qemu_unregister_resettable(OBJECT(bus));','/* deliberately leave reset dangling */'),'machine-keep-cache':('lq_tcg_machine_cache_close(object);','/* deliberately retain cached machine */')}[a.control]
                text=path.read_text();assert text.count(before)==1;path=dist/'machine-control.inc';path.write_text(text.replace(before,after));extra_paths.append(path)
            if name=='reset-root-access.inc' and a.control in ('reset-ignore-pin','reset-ignore-entry','reset-keep-root','reset-keep-rom-handler'):
                before,after={'reset-ignore-pin':('qatomic_read(&root->ref)!=1','false /* deliberately ignore external root pin */'),'reset-ignore-entry':('view.entries!=1 ||','/* deliberately ignore registered callbacks */'),'reset-keep-root':('object_unref(root);','/* deliberately retain root allocation */'),'reset-keep-rom-handler':('lq_tcg_rom_reset_detach();','/* deliberately leave ROM callback allocated */')}[a.control]
                text=path.read_text();assert text.count(before)==1;path=dist/'reset-control.inc';path.write_text(text.replace(before,after));extra_paths.append(path)
            if name=='rom-reset-retire.inc' and a.control=='reset-ignore-rom-pin':
                before='qatomic_read(&handler->ref)!=1';text=path.read_text();assert text.count(before)==1
                path=dist/'rom-control.inc';path.write_text(text.replace(before,'false /* deliberately ignore ROM callback pin */'));extra_paths.append(path)
            if name=='qom-root-retire.inc' and a.control in ('qom-ignore-pin','qom-keep-roots','qom-keep-cache'):
                before,after={'qom-ignore-pin':('qatomic_read(&object->ref)!=1','false /* deliberately ignore container pin */'),'qom-keep-roots':('else object_unref(object);','else { /* deliberately retain root storage */ }'),'qom-keep-cache':('lq_qom_public_root=NULL;lq_qom_internal_root=NULL;','/* deliberately retain raw root caches */')}[a.control]
                text=path.read_text();assert text.count(before)==1;path=dist/'qom-control.inc';path.write_text(text.replace(before,after));extra_paths.append(path)
            if name=='qom-root-retire.inc' and a.control in ('qom-ignore-type','qom-ignore-property'):
                before='while(g_hash_table_iter_next(&iter,NULL,(gpointer *)&property)){';text=path.read_text();assert text.count(before)==1
                ignored='child<resettable-container>' if a.control=='qom-ignore-type' else 'bool'
                path=dist/'qom-property-control.inc';path.write_text(text.replace(before,before+'\n            if(!strcmp(property->type,"'+ignored+'"))continue; /* deliberately ignore unsupported ownership */'));extra_paths.append(path)
            if name=='qom-live-instances.inc' and a.control in ('instances-ignore-live','instances-ignore-retiring'):
                text=path.read_text()
                before='if(lq_qom_instance_counts.live || lq_qom_instance_counts.retiring ||\n       lq_qom_instance_counts.created!=lq_qom_instance_counts.disposed ||\n       qatomic_cmpxchg(&lq_qom_instance_operations,1,LQ_QOM_REGISTRY_CLOSED)!=1)'
                after=('if(qatomic_cmpxchg(&lq_qom_instance_operations,1,LQ_QOM_REGISTRY_CLOSED)!=1)' if a.control=='instances-ignore-live' else 'if(lq_qom_instance_counts.live || (!lq_qom_instance_counts.retiring && (lq_qom_instance_counts.created!=lq_qom_instance_counts.disposed || qatomic_cmpxchg(&lq_qom_instance_operations,1,LQ_QOM_REGISTRY_CLOSED)!=1)))')
                assert text.count(before)==1;text=text.replace(before,after)
                if a.control=='instances-ignore-retiring':
                    before='GHashTable *table=lq_qom_instances;';assert text.count(before)==1;text=text.replace(before,'if(lq_qom_instance_counts.retiring)qatomic_store_release(&lq_qom_instance_operations,LQ_QOM_REGISTRY_CLOSED);\n    '+before)
                path=dist/'instance-control.inc';path.write_text(text);extra_paths.append(path)
            return '#include "'+path.resolve().as_posix()+'"\n'
        def bus_text(text):
            before='    assert(bus->parent);';assert text.count(before)==1
            return '#include "qemu/osdep.h"\n#include "runtime_machine.h"\n'+text.replace(before,('' if a.control=='machine-native-unparent' else '    if(lq_tcg_retiring_default_bus(bus))return;\n')+before)
        replace_native('hw/core/bus.c',bus_text)
        def sysbus_text(text):
            before='BusState *sysbus_get_default(void)\n{';assert text.count(before)==1
            return '#include "qemu/osdep.h"\nstatic bool lq_default_bus_terminal;\n'+text.replace(before,before+'\n    assert(!lq_default_bus_terminal);')+'\n'+include('sysbus-machine-retire.inc')
        replace_native('hw/core/sysbus.c',sysbus_text)
        def qdev_text(text):
            before='Object *qdev_get_machine(void)\n{';start=text.index(before);end=text.index('\n}',start)+2
            assert 'static Object *dev;' in text[start:end]
            return text[:start]+include('qdev-machine-cache.inc')+text[end:]
        replace_native('hw/core/qdev.c',qdev_text)
        def reset_text(text):
            if a.retire_reset_root:
                before='static ResettableContainer *get_root_reset_container(void)\n{';start=text.index(before);end=text.index('\n}',start)+2
                assert 'static ResettableContainer *root_reset_container;' in text[start:end]
                text=text[:start]+include('reset-root-access.inc')+text[end:]
            return text+'\n'+include('reset-object-query.inc')+(include('reset-legacy-count.inc') if a.retire_reset_root else '')
        replace_native('hw/core/reset.c',reset_text)
        if a.retire_qom_roots:
            def qom_text(text):
                if a.inventory_qom_types:
                    marker='static bool enumerating_types;';assert text.count(marker)==1;text=text.replace(marker,marker+'\n'+include('qom-type-ledger.inc'))
                    marker='ti->num_interfaces = i;\n\n    return ti;';assert text.count(marker)==1;text=text.replace(marker,'ti->num_interfaces = i;\n    lq_qom_type_created(ti);\n\n    return ti;')
                    for factory,allocation,owner in (('str','StringProperty *prop = g_malloc0(sizeof(*prop));','klass'),('bool','BoolProperty *prop = g_malloc0(sizeof(*prop));','klass'),('enum','EnumProperty *prop = g_malloc(sizeof(*prop));','klass'),('tm','TMProperty *prop = g_malloc0(sizeof(*prop));','klass'),('link','LinkProperty *prop = g_new0(LinkProperty, 1);','oc')):
                        start=text.index('object_class_property_add_'+factory+'(');end=text.index('\n}',start)+2;part=text[start:end];assert part.count(allocation)==1,factory
                        tag='lq_tcg_qom_class_payload_owned('+owner+',prop,"'+factory+'");'
                        if factory=='str' and a.control=='types-skip-owned':tag='if(strcmp(klass->type->name,"lqemu-type-inventory-probe"))'+tag
                        if factory=='str' and a.control=='types-duplicate-payload':tag+=tag
                        part=part.replace(allocation,allocation+'\n    '+tag);text=text[:start]+part+text[end:]
                if a.retire_qom_properties:
                    for width in ('8','16','32','64'):
                        start=text.index('object_class_property_add_uint'+width+'_ptr(');end=text.index('\n}',start)+2;part=text[start:end]
                        before='return object_class_property_add(';assert part.count(before)==1
                        part=part.replace(before,'ObjectProperty *property=object_class_property_add(')
                        part=part[:-2]+'\n    return lq_tcg_qom_class_property_borrowed(klass,property,(void *)v,"uint'+width+'-ptr");\n}'
                        text=text[:start]+part+text[end:]
                    guarded=['static void type_initialize(TypeImpl *ti)\n{','object_class_property_add(ObjectClass *klass,','ObjectProperty *object_class_property_find(ObjectClass *klass,','void object_class_property_iter_init(','ObjectProperty *object_property_iter_next(','void object_property_iter_init(']
                    guarded+=['object_class_property_add_'+kind+'(' for kind in ('str','bool','enum','tm','link','uint8_ptr','uint16_ptr','uint32_ptr','uint64_ptr')]
                    for signature in guarded:
                        start=text.index(signature);body=text.index('\n{',start)+2;text=text[:body]+'\n    lq_qom_properties_admit();'+text[body:]
                    text+='\n'+include('qom-class-properties-retire.inc')
                if a.seal_qom_instances:
                    marker='#define MAX_INTERFACES 32';assert text.count(marker)==1;text=text.replace(marker,include('qom-live-instances.inc')+'\n'+marker)
                    for before,after in (
                        ('static void object_initialize_with_type(Object *obj, size_t size, TypeImpl *type)\n{','static void object_initialize_with_type(Object *obj, size_t size, TypeImpl *type)\n{\n    lq_qom_registry_enter();lq_qom_instance_created(obj,type->name);'),
                        ('object_post_init_with_type(obj, type);','object_post_init_with_type(obj, type);\n    lq_qom_registry_leave();'),
                        ('static Object *object_new_with_type(Type type)\n{','static Object *object_new_with_type(Type type)\n{\n    lq_qom_registry_enter();'),
                        ('obj->free = obj_free;\n\n    return obj;','obj->free = obj_free;\n\n    lq_qom_registry_leave();return obj;'),
                        ('static void object_finalize(void *data)\n{','static void object_finalize(void *data)\n{\n    lq_qom_registry_enter();'),
                        ('g_assert(obj->parent == NULL);\n    if (obj->free) {\n        obj->free(obj);\n    }','g_assert(obj->parent == NULL);\n    LqQomInstance *retiring=lq_qom_instance_retiring(obj);\n    if (obj->free) {\n        obj->free(obj);\n    }\n    lq_qom_instance_disposed(retiring);lq_qom_registry_leave();')):
                        assert text.count(before)==1; text=text.replace(before,after)
                start=text.index('Object *object_get_root(void)\n{');end=text.index('static void object_get_child_property(',start)
                assert 'Object *object_get_internal_root(void)' in text[start:end]
                return text[:start]+include('qom-root-access.inc')+'\n'+text[end:]+'\n'+include('qom-root-retire.inc')
            replace_native('qom/object.c',qom_text)
            if a.retire_qom_properties:
                def qdev_properties_text(text):
                    start=text.index('static void qdev_class_add_property(');end=text.index('\n}',start)+2;part=text[start:end]
                    before='                                       (Property *)prop);';assert part.count(before)==1
                    part=part.replace(before,before+'\n        lq_tcg_qom_class_property_borrowed(oc,op,(void *)prop,"qdev-property");');text=text[:start]+part+text[end:]
                    start=text.index('static void qdev_class_add_legacy_property(');end=text.index('\n}',start)+2;part=text[start:end]
                    part=part.replace('    object_class_property_add(','    ObjectProperty *op=object_class_property_add(')
                    part=part[:-2]+'\n    lq_tcg_qom_class_property_borrowed(OBJECT_CLASS(dc),op,(void *)prop,"qdev-legacy-property");\n}';text=text[:start]+part+text[end:]
                    return '#include "qemu/osdep.h"\n#include "runtime_qom_types.h"\n'+text
                replace_native('hw/core/qdev-properties.c',qdev_properties_text)
                for key,count in (('event-loop-base.c',3),('iothread.c',3),('block/throttle-groups.c',2)):
                    def parameter_text(text,key=key,count=count):
                        call='object_class_property_add(';assert text.count(call)==count,key
                        text=text.replace(call,'lq_class_parameter_borrowed(')
                        wrapper='static ObjectProperty *lq_class_parameter_borrowed(ObjectClass *klass,const char *name,const char *type,ObjectPropertyAccessor *get,ObjectPropertyAccessor *set,ObjectPropertyRelease *release,void *opaque)\n{\n    ObjectProperty *property=object_class_property_add(klass,name,type,get,set,release,opaque);\n    return lq_tcg_qom_class_property_borrowed(klass,property,opaque,"'+key+'");\n}\n'
                        return '#include "qemu/osdep.h"\n#include "qom/object.h"\n#include "runtime_qom_types.h"\n'+wrapper+text
                    replace_native(key,parameter_text)

                extra_paths.append(private/'tcg-arm-qom-properties-test.inc')

            extra_paths.extend([own/'runtime_qom.h',private/'tcg-arm-qom-roots-test.inc'])
            if a.seal_qom_instances:extra_paths.extend([own/'runtime_qom_instances.h',private/'tcg-arm-qom-instances-test.inc'])
            if a.inventory_qom_types:extra_paths.extend([own/'runtime_qom_types.h',private/'tcg-arm-qom-type-inventory-test.inc'])

        if a.retire_reset_root:
            replace_native('hw/core/loader.c',lambda text:text+'\n'+include('rom-reset-retire.inc'))
            container_source=private/'reset-container-owned.c';extra_paths.append(container_source)
            text=container_source.read_text()
            if a.control=='reset-keep-array':
                before='g_ptr_array_free(container->children,true);';assert text.count(before)==1;text=text.replace(before,'/* deliberately leak the collection array */')
            replace_native('hw/core/resetcontainer.c',lambda ignored:text)
            extra_paths.extend([own/'runtime_reset.h',private/'tcg-arm-reset-root-test.inc'])

        shutdown_command=list(next(c for c in candidate['commands'] if c[c.index('-c')+1].endswith('runtime_shutdown.c')))
        shutdown_source=own/'runtime_shutdown.c';shutdown_old=shutdown_command[shutdown_command.index('-o')+1]
        shutdown_copy=dist/'shutdown-terminal.c';text=shutdown_source.read_text()
        before='return progress.code_bytes && progress.context_bytes ? 0 : -EIO;';assert text.count(before)==1
        text=text.replace(before,'if(progress.code_bytes && progress.context_bytes)qatomic_store_release(&lq_runtime_released,true);\n    '+before)
        shutdown_copy.write_text('#include "qemu/osdep.h"\n#include "qemu/atomic.h"\n#include "runtime_machine.h"\nstatic bool lq_runtime_released;\nbool lq_tcg_terminal_runtime_released(void){return qatomic_load_acquire(&lq_runtime_released); }\n'+text)
        shutdown_obj=dist/'shutdown-terminal.obj'
        for flag,value in (('-c',str(shutdown_copy)),('-o',str(shutdown_obj)),('-MF',str(shutdown_obj)+'.d'),('-MQ',str(shutdown_obj))):shutdown_command[shutdown_command.index(flag)+1]=value
        assert objects.count(shutdown_old)==1;objects[objects.index(shutdown_old)]=str(shutdown_obj)
        extra_commands.append(shutdown_command);extra_paths.extend([shutdown_source,shutdown_copy,own/'runtime_machine.h',private/'tcg-arm-machine-retire-test.inc'])
    new_rsp=dist/'machine.rsp';new_rsp.write_text('\n'.join(shlex.quote(path) for path in objects)+'\n')
    exe=dist/'machine-test.exe';link=list(candidate['linkCommand']);link[link.index('@'+str(rsp))]='@'+str(new_rsp);link[link.index('-o')+1]=str(exe)
    if a.retire_reset_root:link.append('-Wl,--wrap=g_ptr_array_free')
    if a.retire_qom_properties:link.append('-Wl,--wrap=g_hash_table_unref')
    link=[('-Wl,-Map,'+str(dist/'machine-test.map')) if arg.startswith('-Wl,-Map,') else arg for arg in link]
    # Discover every header with the actual preprocessing flags before
    # compiling any object. Inventory-known native files must match too.
    dependency_commands=[];dependencies={};native_verified=0
    for i,compile_command in enumerate([command,*extra_commands]):
        dep=[];skip=False
        for arg in compile_command:
            if skip:skip=False;continue
            if arg in ('-o','-MF','-MQ','-MT'):skip=True;continue
            if arg in ('-c','-MD','-MMD','-MP'):continue
            dep.append(arg)
        dep+=['-M','-MT','lqdeps'];dependency_commands.append(dep)
        scan=subprocess.run(dep,cwd=a.build,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        (dist/f'dependencies-{i}.log').write_bytes(scan.stdout);(dist/f'dependencies-{i}-diagnostics.log').write_bytes(scan.stderr)
        assert scan.returncode==0,('dependencies',i)
        payload=scan.stdout.decode().replace('\r\n','\n').replace('\\\n',' ').split(':',1)[1]
        names=[re.sub(r'\\([ \t#])',r'\1',name).replace('$$','$') for name in re.findall(r'(?:\\[ \t#]|[^\s])+',payload)]
        for name in names:
            path=Path(name);path=path.resolve() if path.is_absolute() else (a.build/path).resolve()
            assert path.is_file(),path;digest=sha(path);dependencies[path]=digest
            relative=path.relative_to(native_root).as_posix() if path.is_relative_to(native_root) else path.relative_to(a.build.resolve()).as_posix() if path.is_relative_to(a.build.resolve()) else None
            record=inventory['includes'].get(relative) or inventory['sources'].get(relative)
            if record:assert digest==record['sha256'],relative;native_verified+=1
    compiler=Path(shutil.which(command[0])).resolve();dependencies[compiler]=sha(compiler)
    # Bind explicit static archives and every externally stored thin member.
    # Keep their binary bytes outside source ZIPs; verify hashes again at exit.
    archive_inputs={};archive_members={};archive_commands=[];archive_tool=compiler.with_name('ar.exe')
    assert archive_tool.is_file();dependencies[archive_tool]=sha(archive_tool)
    for arg in link:
        if not (arg.endswith('.a') or (arg.startswith('@') and arg!='@'+str(new_rsp))):continue
        path=Path(arg[1:] if arg.startswith('@') else arg);path=path.resolve() if path.is_absolute() else (a.build/path).resolve()
        assert path.is_file(),path;archive_inputs[str(path)]=sha(path)
        with path.open('rb') as stream:thin=stream.read(8)==b'!<thin>\n'
        if thin:
            cmd=[str(archive_tool),'t',str(path)];archive_commands.append(cmd)
            scan=subprocess.run(cmd,cwd=a.build,stdout=subprocess.PIPE,stderr=subprocess.PIPE);assert scan.returncode==0
            (dist/f'archive-{len(archive_commands)}.log').write_bytes(scan.stdout+scan.stderr)
            members=[]
            for name in scan.stdout.decode().splitlines():
                member=Path(name);member=member.resolve() if member.is_absolute() else (path.parent/member).resolve()
                assert member.is_file(),member;archive_inputs[str(member)]=sha(member);members.append(str(member))
            archive_members[str(path)]=members
    archives_file=dist/'archive-bindings.json';archives_file.write_text(json.dumps(dict(inputs=archive_inputs,thinMembers=archive_members,commands=archive_commands),indent=2))
    extra_paths.append(archives_file)
    paths=[Path(path) for path in lib['sourceBindings']]+[Path(__file__),fixture,a.library,a.candidate,a.inventory,a.preserved,new_rsp,*extra_paths,*dependencies]
    data={path.resolve():path.read_bytes() for path in paths};bindings={str(path):hashlib.sha256(raw).hexdigest() for path,raw in data.items()}
    (dist/'prebuild-sources.json').write_text(json.dumps(bindings,indent=2));(dist/'prebuild-source-members.json').write_text(json.dumps({str(p):str(i) for i,p in enumerate(data)},indent=2))
    with zipfile.ZipFile(dist/'prebuild-sources.zip','x',zipfile.ZIP_DEFLATED) as z:
        for i,raw in enumerate(data.values()):z.writestr(str(i),raw)
    for compiled_command in [command,*extra_commands]:compiled_command.insert(1,'-Werror')
    commands=[command,*extra_commands,link]
    for i,cmd in enumerate(commands):
        with (dist/f'build-{i}.log').open('wb') as log:r=subprocess.run(cmd,cwd=a.build,stdout=log,stderr=subprocess.STDOUT)
        assert r.returncode==0,('build',i)
    env=os.environ.copy();env.update({name:'1' for name in ('LASECSIMUL_LQEMU_DRAIN_THROUGH_IO','LASECSIMUL_LQEMU_IO_CLEANUP','LASECSIMUL_LQEMU_RCU_STOP','LASECSIMUL_LQEMU_RCU_SELFTEST','LASECSIMUL_LQEMU_TCG_RELEASE','LASECSIMUL_LQEMU_CPU_TCG_RELEASE','LASECSIMUL_LQEMU_TCG_CONTEXT_RELEASE','LASECSIMUL_LQEMU_TCG_CONTEXT_SELFTEST','LASECSIMUL_LQEMU_CORE_RUNTIME_BRIDGE','LASECSIMUL_LQEMU_CORE_INSTANCE','LASECSIMUL_LQEMU_CORE_RETIRE','LASECSIMUL_LQEMU_CORE_RETIRE_AS','LASECSIMUL_LQEMU_CORE_OWNER_FIBER','LASECSIMUL_LQEMU_CORE_RETIRE_CPU','LASECSIMUL_LQEMU_CORE_DISPOSE_GRAPH','LASECSIMUL_LQEMU_CORE_CHIP_CONFIG','LASECSIMUL_LQEMU_CORE_RELEASE_RUNTIME','LASECSIMUL_LQEMU_CORE_OWNED_MAPPINGS')})
    env.update({name:'0' for name in ('LASECSIMUL_LQEMU_CPU_AS_RELEASE','LASECSIMUL_LQEMU_CPU_UNREALIZE','LASECSIMUL_LQEMU_ARM_MPU_RELEASE','LASECSIMUL_LQEMU_PUBLIC_ENGINE','LASECSIMUL_LQEMU_PUBLIC_FREQUENCY')})
    if a.integrate_roots:env['LASECSIMUL_LQEMU_RUNTIME_FAILURE']=str(a.runtime_failure)
    runs=[]
    native_cases=[(clock,stage) for clock in ('legacy','rational') for stage in (range(12) if a.failure_matrix else (a.runtime_failure,))]
    for clock,stage in native_cases:
        if a.integrate_roots:env['LASECSIMUL_LQEMU_RUNTIME_FAILURE']=str(stage)
        env['LASECSIMUL_LQEMU_CLOCK']=clock;cmd=[str(exe),*candidate['runs'][0]['command'][1:]]
        try:r=subprocess.run(cmd,cwd=a.build,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60);code=r.returncode;out=r.stdout;timed_out=False
        except subprocess.TimeoutExpired as e:code=None;out=e.stdout or b'';timed_out=True
        expected={'ignore-pin':'lq_tcg_retire_global_spaces(&value)==-EBUSY','skip-grace':'status==-EAGAIN && value->spaces==2 && !value->spaces_grace_complete','keep-empty':'!value->cache_released || !spaces_history_released','ignore-history':'history_status==-EBUSY','ignore-late-history':'!value->cache_released','region-ignore-pin':'lq_tcg_retire_global_regions(&count)==-EBUSY && count==77','region-keep-storage':'qatomic_read(&observed_free[14])==1 && qatomic_read(&observed_free[15])==1','machine-ignore-pin':'lq_tcg_retire_machine(&count)==-EBUSY && count==77','machine-keep-reset':'lq_tcg_reset_object_count(objects[4])==0','machine-keep-cache':'lq_tcg_machine_cache_closed()','machine-native-unparent':'bus->parent','machine-probe-bus-getter':'!lq_default_bus_terminal','machine-probe-cache-getter':'!lq_machine_cache_terminal','reset-ignore-pin':'lq_tcg_retire_reset_root(&count)==-EBUSY && count==77','reset-ignore-entry':'lq_tcg_retire_reset_root(&count)==-EBUSY && count==77','reset-keep-array':'reset_array_releases==1','reset-keep-root':'qatomic_read(&observed_free[6])==1','reset-probe-late-reset':'!lq_reset_root_terminal','reset-ignore-rom-pin':'lq_tcg_retire_reset_root(&count)==-EBUSY && count==77','reset-keep-rom-handler':'qatomic_read(&observed_free[7])==1','roots-skip-prepare':'lq_tcg_rcu_retirement_open()','roots-skip-finish':'!current_machine && !get_system_memory() && !get_system_io() && lq_tcg_reset_root_closed()','roots-repost-shutdown':'!r->roots.io_joined','qom-ignore-pin':'qom_pins_returned==3 && qom_unknown_refused && qom_property_refused','qom-keep-roots':'qatomic_read(&qom_frees[i])==1','qom-keep-cache':'lq_tcg_qom_roots_closed()','qom-probe-public':'!lq_qom_root_terminal','qom-probe-internal':'!lq_qom_root_terminal','qom-ignore-type':'qom_pins_returned==3 && qom_unknown_refused && qom_property_refused','qom-ignore-property':'qom_pins_returned==3 && qom_unknown_refused && qom_property_refused','instances-ignore-live':'instances_static_refused && instances_live_refused && instances_retiring_refused && instances_storage_freed==1','instances-ignore-retiring':'instances_static_refused && instances_live_refused && instances_retiring_refused && instances_storage_freed==1','instances-skip-unassigned':'state->unassigned==1','instances-late-new':'QOM instance operation after terminal registry close','instances-late-initialize':'QOM instance operation after terminal registry close','types-skip-owned':'indexed && initialized && properties==6 && owned==5','types-duplicate-payload':'Duplicate QOM class payload owner','properties-ignore-unknown':'properties_unknown_refused && properties_reader_refused','properties-ignore-reader':'lq_tcg_retire_qom_properties(&value)==-EBUSY','properties-keep-tables':'properties_property_frees==properties_property_count','properties-keep-payloads':'properties_payload_frees==properties_payload_count','properties-free-borrowed':'!properties_is_borrowed(pointer)','properties-late-find':'QOM class property operation after terminal retirement','properties-late-add':'QOM class property operation after terminal retirement','properties-late-iterator':'QOM class property operation after terminal retirement','properties-late-class-init':'QOM class property operation after terminal retirement'}.get(a.control)
        log_name=clock+(f'-failure-{stage}' if a.failure_matrix else '')+'.log'
        log=dist/log_name;log.write_bytes(out)
        ok=(not timed_out and code!=0 and expected.encode() in out) if expected else code==0 and (b'ARM QOM properties: tables=' if a.retire_qom_properties else b'ARM QOM types: indexed=' if a.inventory_qom_types else b'ARM QOM instances: created=' if a.seal_qom_instances else b'ARM QOM roots: roots=' if a.retire_qom_roots else b'ARM integrated roots: failedBootstrap=' if a.integrate_roots and stage else b'ARM integrated roots: frees=10' if a.integrate_roots else b'ARM reset root: objects=2 root=1 romHandler=1 array=1' if a.retire_reset_root else b'ARM machine retired: objects=6' if a.retire_machine else b'ARM global regions: freed=2' if a.retire_regions else b'ARM global spaces: spaces=2' if a.retire_spaces else b'ARM machine roots: observed=1') in out
        runs.append(dict(clock=clock,runtimeFailure=stage,log=log_name,control=a.control,expectedFault=expected,passed=ok,command=cmd,returncode=code,timedOut=timed_out,output=out.decode(errors='replace'),logSha256=sha(log)))
        print(clock,'stage='+str(stage),'negative detected' if ok and expected else 'passed' if ok else 'FAILED',flush=True)
    for path,raw in data.items():assert path.read_bytes()==raw,path
    for path,digest in baseline.items():assert sha(path)==digest,path
    for path,digest in protected.items():assert sha(path)==digest,path
    for path,digest in archive_inputs.items():assert sha(path)==digest,path
    report=dict(passed=all(r['passed'] for r in runs),archiveInputs=archive_inputs,thinArchiveMembers=archive_members,archiveCommands=archive_commands,control=a.control,dependencyCommands=dependency_commands,headerBindings={str(path):digest for path,digest in dependencies.items()},inventoryInputsVerified=native_verified,runs=runs,commands=commands,sourceBindings=bindings,sourceZipSha256=sha(dist/'prebuild-sources.zip'),objects=baseline,linkedObjects={str((a.build/path).resolve() if not Path(path).is_absolute() else Path(path)):sha(a.build/path if not Path(path).is_absolute() else path) for path in objects},executableSha256=sha(exe),preserved=protected,providerSha256=lib['dllSha256'],retireSpaces=a.retire_spaces,retireRegions=a.retire_regions,retireMachine=a.retire_machine,retireResetRoot=a.retire_reset_root,integrateRoots=a.integrate_roots,retireQomRoots=a.retire_qom_roots,sealQomInstances=a.seal_qom_instances,inventoryQomTypes=a.inventory_qom_types,retireQomProperties=a.retire_qom_properties,qomPublicOnly=a.qom_public_only,qomNativeTree=a.qom_native_tree,callerFiber=a.caller_fiber,runtimeFailure=a.runtime_failure,failureMatrix=a.failure_matrix,scope='Private global-space retirement before RCU stop and optional global-region disposal after runtime stop; optional terminal machine/bus/accelerator retirement; optional reset-root/container-array retirement and integrated resumable close for successful bootstrap and injected realization failures; optional pure-container QOM root retirement; no type retirement, restart or unload acceptance')
    a.output.write_text(json.dumps(report,indent=2)+'\n');return 0 if report['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
