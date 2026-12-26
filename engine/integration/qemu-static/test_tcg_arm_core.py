"""Construct an ARM core without the legacy STM32 board and execute real Thumb.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import zipfile
import xml.etree.ElementTree as ET
from test_owned_runner import ROOT, sha


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('build','dist','acceptance','inventory','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--control',choices=['normal','api-ceil','api-no-publish','api-version','api-service','api-close','api-idle-counter','api-kick','api-stop','ops-ignore-owner','ops-skip-watch','ops-skip-invalidate','ops-skip-load','bridge-copy','bridge-owner','bridge-reentry','no-owner-graph','no-owner-thread','no-owner-history','failed-cpu-allow-incomplete','failed-cpu-no-unregister','failed-owner-keep-ptimer','failed-owner-keep-dwt-clock','failed-owner-keep-dwt-region','failed-owner-keep-memory','failed-owner-keep-clock','failed-owner-keep-prepare','failed-owner-skip-as','registered-keep-normal-timers','registered-early-receipt','registered-skip-unregister','registered-keep-timers','unstarted-ignore-cpu-pin','unstarted-ignore-realize-marker','empty-early-runtime','empty-keep-nodes','instance-skip-map-receipt','instance-early-cpu-release','slice-skip-process','slice-skip-work','wrong-model','double-clock','keep-timer','keep-clock','open-gate','keep-bus',
                                           'as-keep-listener','as-skip-commit','as-early-completion',
                                           'fiber-skip-stop','cpu-skip-flush','cpu-keep-registration',
                                           'cpu-early-completion','cpu-skip-mpu','graph-ignore-core-pin',
                                           'graph-ignore-clock-pin','graph-keep-devices','graph-keep-container','runtime-skip-join','runtime-skip-code','runtime-skip-contexts','map-ignore-binding','map-early-completion','map-no-receipt','restore-skip-regs','restore-skip-fpscr','restore-skip-mpu','restore-early-mutate','state-skip-irq','state-skip-timer','state-skip-dwt','state-allow-bound','state-allow-fraction','state-early-cpu','state-allow-warp','state-ignore-hold','state-leave-irq','bound-wire-reserved','bound-ignore-dwt','bound-allow-native','bound-ignore-phase','core-skip-cpu','core-skip-timer','core-skip-dwt','core-early-notify','core-early-cpu','core-ignore-frontier','core-allow-service','profile-clock','profile-irqs','profile-priority','profile-old','profile-early-graph'],default='normal')
    parser.add_argument('--retire-devices',action='store_true')
    parser.add_argument('--retire-address-spaces',action='store_true')
    parser.add_argument('--owner-fiber',action='store_true')
    parser.add_argument('--retire-cpu',action='store_true')
    parser.add_argument('--no-debug-seed',action='store_true')
    parser.add_argument('--dispose-graph',action='store_true')
    parser.add_argument('--release-runtime',action='store_true')
    parser.add_argument('--run-transaction',action='store_true')
    parser.add_argument('--compare-prepared',action='store_true')
    parser.add_argument('--instance',action='store_true')
    parser.add_argument('--rollback-empty',action='store_true')
    parser.add_argument('--failed-owner',action='store_true')
    parser.add_argument('--failed-stage',type=int,choices=range(5,12),default=5)
    parser.add_argument('--failed-matrix',action='store_true')
    parser.add_argument('--runtime-bridge',action='store_true')
    parser.add_argument('--public-engine',action='store_true')
    parser.add_argument('--public-frequency',action='store_true')
    parser.add_argument('--public-failures',action='store_true')
    parser.add_argument('--public-hz',type=int)
    parser.add_argument('--public-rational',action='store_true')
    parser.add_argument('--runtime-operations',action='store_true')
    parser.add_argument('--runtime-failures',action='store_true')
    parser.add_argument('--runtime-no-assertions',action='store_true')
    parser.add_argument('--empty-runtime',action='store_true')
    parser.add_argument('--empty-matrix',action='store_true')
    parser.add_argument('--empty-reject-started',action='store_true')
    parser.add_argument('--owned-mappings',action='store_true')
    parser.add_argument('--restore-cpu',action='store_true')
    parser.add_argument('--restore-state',action='store_true')
    parser.add_argument('--snapshot-bound',action='store_true')
    parser.add_argument('--restore-core',action='store_true')
    parser.add_argument('--chip-config',action='store_true')
    parser.add_argument('--chip-profile',choices=['reference','variant'],default='reference')
    parser.add_argument('--owned-ptimer',action='store_true')
    args=parser.parse_args()
    args.public_engine=args.public_engine or args.public_frequency or args.public_failures or args.public_hz is not None or args.public_rational or args.control.startswith('api-')
    if args.public_hz is not None and not 1<=args.public_hz<=10**12:raise ValueError('public reset frequency out of range')
    args.runtime_operations=args.runtime_operations or args.control.startswith('ops-')
    args.runtime_bridge=args.runtime_operations or args.runtime_bridge or args.runtime_failures or args.runtime_no_assertions or args.control.startswith('bridge-')
    if args.runtime_no_assertions and args.control!='normal':raise ValueError('assertion-free runtime requires normal control')
    args.run_transaction=args.run_transaction or args.control.startswith('slice-')
    args.rollback_empty=args.rollback_empty or args.control.startswith(('empty-','unstarted-','registered-'))
    args.empty_runtime=args.empty_runtime or args.empty_matrix or args.control in ('no-owner-graph','no-owner-thread')
    args.empty_reject_started=args.empty_reject_started or args.control=='no-owner-history'
    args.failed_owner=args.failed_owner or args.empty_reject_started or args.failed_matrix or args.failed_stage!=5 or args.control.startswith(('failed-owner-','failed-cpu-'))
    if args.failed_matrix and args.control!='normal':raise ValueError('matrix requires normal control')
    if args.failed_owner and args.rollback_empty:raise ValueError('failed-owner and rollback-empty fixtures are distinct')
    if args.empty_runtime and (args.failed_owner or args.rollback_empty):raise ValueError('empty runtime is a separate fixture')
    args.instance=args.instance or args.public_engine or args.runtime_bridge or args.empty_runtime or args.failed_owner or args.rollback_empty or args.control.startswith('instance-')
    if args.instance:
        if args.compare_prepared or args.chip_profile!='reference' or args.restore_cpu or args.restore_state or args.restore_core or args.snapshot_bound:
            raise ValueError('instance fixture requires the reference profile without restore/comparison modes')
        args.chip_config=args.owned_mappings=args.release_runtime=True
    if args.compare_prepared and (not args.run_transaction or args.control!='normal'):
        raise ValueError('prepared comparison requires normal run-transaction mode')
    if args.control.startswith('profile-'):args.chip_profile='variant'
    args.chip_config=args.chip_config or args.chip_profile=='variant'
    args.snapshot_bound=args.snapshot_bound or args.control.startswith('bound-')
    args.restore_core=args.restore_core or args.control.startswith('core-')
    if args.restore_core and args.snapshot_bound:raise ValueError('select bound archive or bound restore suite')
    args.restore_state=args.restore_state or args.restore_core or args.snapshot_bound or args.control.startswith('state-')
    if args.chip_profile=='variant' and (args.restore_state or args.restore_cpu):raise ValueError('restore fixtures require reference frequency/topology')
    if args.restore_state and (args.restore_cpu or args.control.startswith('restore-')):raise ValueError('select one restore suite')
    args.restore_cpu=args.restore_cpu or args.control.startswith('restore-')
    args.owned_mappings=args.owned_mappings or args.chip_config or args.restore_state or args.restore_cpu or args.control.startswith('map-')
    args.release_runtime=args.release_runtime or args.control.startswith('runtime-')
    args.dispose_graph=args.dispose_graph or args.owned_mappings or args.release_runtime or args.control.startswith('graph-')
    args.retire_cpu=args.retire_cpu or args.dispose_graph or args.control.startswith('cpu-')
    if args.no_debug_seed and not args.retire_cpu:raise ValueError('debug seed switch requires CPU retirement')
    args.owner_fiber=args.owner_fiber or args.retire_cpu or args.control.startswith('fiber-')
    retire_as=args.owner_fiber or args.retire_address_spaces or args.control.startswith('as-')
    retire=retire_as or args.retire_devices or args.control in ('keep-timer','keep-clock','open-gate','keep-bus')
    base=args.build.resolve();dist=args.dist.resolve();own=ROOT/'engine/cpu/tcg'
    accepted=json.loads(args.acceptance.read_text())
    inventory=json.loads(args.inventory.read_text())
    identity={n:sha(base/n) for n in ('qemu-system-arm.exe','lqemu-arm.dll')}
    if not accepted['passed'] or sha(args.inventory)!=accepted['inventorySha256'] or any(identity[n]!=accepted[k] for n,k in [
            ('qemu-system-arm.exe','exeSha256'),('lqemu-arm.dll','dllSha256')]):
        raise ValueError('accepted producer differs')
    objects=shlex.split((base/'lqemu.rsp').read_text());before={p:sha(base/p) for p in objects}
    entries=json.loads((base/'compile_commands.json').read_text())
    entry=next(e for e in entries if e['file'].replace('\\','/').endswith('/target/arm/cpu.c'))
    native_sources={}
    native_paths={}
    for name in ('target/arm/cpu.c','hw/arm/armv7m.c','system/main.c','system/physmem.c','accel/tcg/tb-maint.c','target/arm/tcg/tlb_helper.c','accel/tcg/icount-common.c','target/arm/machine.c','hw/intc/armv7m_nvic.c','hw/core/ptimer.c','hw/misc/armv7m_dwt.c','accel/tcg/tcg-accel-ops-rr.c','gdbstub/gdbstub.c','target/arm/gdbstub.c'):
        record=inventory['sources'][name]
        if len(record['objects'])!=1 or objects.count(record['objects'][0])!=1:
            raise ValueError('native source must have one linked object: '+name)
        compile_row=next(e for e in entries if e.get('output','').replace('\\','/')==record['objects'][0])
        path=(Path(compile_row['directory'])/compile_row['file']).resolve()
        if sha(path)!=record['sha256']:
            raise ValueError('native source differs from accepted inventory: '+name)
        native_sources[name]=dict(sha256=sha(path),object=record['objects'][0])
        native_paths[name]=path
    dist.mkdir(parents=True,exist_ok=False)
    descriptor_inputs={p:p.read_bytes() for p in [ROOT/'engine/tools/compile_chip.py',*[
        ROOT/'engine/chips'/n for n in ('cortex-m4f.xml','stm32.xml','stm32f4.xml','stm32f405.xml')]]}
    generated_descriptors=[]
    for original in list(descriptor_inputs)[1:]:
        tree=ET.fromstring(descriptor_inputs[original])
        if tree.get('extends'):tree.set('extends','descriptor-'+tree.get('extends'))
        if args.chip_profile=='variant':
            if original.name=='cortex-m4f.xml':
                cpu=tree.find('cpu');cpu.set('reset-hz','8000000');cpu.set('irq-lines','128');cpu.set('priority-bits','5')
            if original.name=='stm32.xml':
                for clock in tree.findall('./clocks/clock'):clock.set('reset-hz','8000000')
            if original.name=='stm32f405.xml':tree.set('name','construction-profile-variant')
        if args.public_hz and original.name=='cortex-m4f.xml':tree.find('cpu').set('reset-hz',str(args.public_hz))
        target=dist/('descriptor-'+original.name);ET.ElementTree(tree).write(target,encoding='utf8',xml_declaration=True)
        generated_descriptors.append(target)
    for version in (2,3):
        image=dist/f'chip-profile-v{version}.lqchip'
        subprocess.run([sys.executable,str(ROOT/'engine/tools/compile_chip.py'),str(dist/'descriptor-stm32f405.xml'),
                        '--format',str(version),'--output',str(image)],check=True)
        generated_descriptors.append(image)
    profile_header=dist/'chip-profile.h'
    profile_header.write_text(''.join('static const uint8_t '+name+'[]={'+','.join(str(b) for b in path.read_bytes())+'};\n'
        for name,path in [('chip_profile_image',dist/'chip-profile-v3.lqchip'),('chip_profile_legacy',dist/'chip-profile-v2.lqchip')]))
    generated_descriptors.append(profile_header)
    source=own/'arm_core.c'
    if args.control.startswith(('empty-','unstarted-','registered-')):
        data=source.read_text()
        anchor,replacement={
            'empty-early-runtime':('core->state=CORE_FAILED_EMPTY;','core->state=CORE_FAILED_EMPTY;core_runtime_used=false;'),
            'empty-keep-nodes':('object_unparent(OBJECT(nodes[i]));','/* deliberately retain the bus/QOM roots */'),
            'unstarted-ignore-cpu-pin':('qatomic_load_acquire(&OBJECT(cpu)->ref)!=1','false'),
            'registered-early-receipt':('if(!lq_tcg_arm_core_cpu_reclaimed(core))return -EAGAIN;','/* deliberately skip registered CPU grace period */'),
            'registered-skip-unregister':('\n    cpu_exec_unrealizefn(cpu);','\n    /* deliberately keep registration and TCG cache */'),
            'registered-keep-timers':('core_cpu_timers_close(arm);','/* deliberately retain failed CPU timers */'),
            'registered-keep-normal-timers':('core_cpu_timers_close(system->cpu);','/* deliberately retain normal CPU timers */'),
            'unstarted-ignore-realize-marker':('if(arm->env.nvic || core->system.nvic.cpu','if(core->system.nvic.cpu'),
        }[args.control]
        if data.count(anchor)!=1:raise ValueError('empty rollback control anchor not unique')
        source=dist/'empty-core-control.c';source.write_text(data.replace(anchor,replacement))
    if args.control.startswith('failed-cpu-'):
        data=source.read_text()
        anchor,replacement={
            'failed-cpu-allow-incomplete':('cpu->cpu_ases_count==1 && cpu->num_ases==1','cpu->num_ases==1'),
            'failed-cpu-no-unregister':('if(core->failed_cpu_unrealized)cpu_exec_unrealizefn(cpu);','if(core->failed_cpu_unrealized){ /* deliberately retain native CPU registration */ }'),
        }[args.control]
        if data.count(anchor)!=1:raise ValueError('failed CPU control anchor not unique')
        source=dist/'failed-cpu-control.c';source.write_text(data.replace(anchor,replacement))
    if args.control.startswith('failed-owner-') and args.control!='failed-owner-skip-as':
        data=source.read_text()
        signature='int lq_tcg_arm_core_'+('prepare_failed' if args.control=='failed-owner-keep-prepare' else 'quiesce_failed')+'('
        start=data.index(signature);end=data.index('\n}\n',start)+3
        body=data[start:end]
        anchor={
            'failed-owner-keep-memory':'memory_region_del_subregion(&system->container,core->failed_regions[i]);',
            'failed-owner-keep-clock':'clock_clear_callback(system->systick[M_REG_NS].cpuclk);',
            'failed-owner-keep-ptimer':'if(systick->ptimer){ptimer_free(systick->ptimer);systick->ptimer=NULL;}',
            'failed-owner-keep-dwt-clock':'if(core->failed_dwt)clock_clear_callback(system->dwt.cpuclk);',
            'failed-owner-keep-dwt-region':'memory_region_del_subregion(&system->container,core->failed_regions[i]);',
            'failed-owner-keep-prepare':'for(unsigned i=0;i<count;++i)object_unparent(OBJECT(nodes[i]));',
        }[args.control]
        if body.count(anchor)!=1:raise ValueError('failed owner control anchor not unique')
        source=dist/'failed-owner-core-control.c'
        replacement=('if(core->failed_regions[i]!=&system->dwt.demcr_mem)'+anchor if args.control=='failed-owner-keep-dwt-region' else '(void)0; /* deliberately retain failed owner resource */')
        source.write_text(data[:start]+body.replace(anchor,replacement)+data[end:])
    if args.control!='normal' and not args.control.startswith(('api-','ops-','bridge-','no-owner-','failed-cpu-','failed-owner-','empty-','unstarted-','registered-','instance-','slice-','as-','fiber-','runtime-','restore-','state-','bound-','core-','profile-')) and args.control not in ('cpu-skip-flush','map-early-completion','map-no-receipt'):
        text=source.read_text()
        anchor,replacement={
            'map-ignore-binding':(' || lq_tcg_arm_map_bound(io)',''),
            'wrong-model':('ARM_CPU_TYPE_NAME("cortex-m4")','ARM_CPU_TYPE_NAME("cortex-m3")'),
            'double-clock':('1000000000000.0 / cfg->clock_hz','2000000000000.0 / cfg->clock_hz'),
            'keep-timer':('ptimer_free(systick->ptimer);','/* Negative control: leave the live timer queued. */'),
            'keep-clock':('clock_clear_callback(system->dwt.cpuclk);','/* Negative control: retain the DWT callback. */'),
            'open-gate':('if (!lq_tcg_exit_gate_detach(&runner->exit_gate)) return -EBUSY;','/* Negative control: allow an open exit gate. */'),
            'keep-bus':('object_unparent(OBJECT(devices[i]));','/* Negative control: leave default-bus/reset roots. */'),
            'cpu-keep-registration':('qdev_unrealize(DEVICE(cpu));','/* Deliberately retain CPU registration. */'),
            'cpu-early-completion':('call_rcu(&core->cpu_retirement, core_cpu_rcu_done, rcu);','core_cpu_rcu_done(&core->cpu_retirement);'),
            'cpu-skip-mpu':('lqemu_arm_mpu_storage(cpu, true);','/* Deliberately retain MPU allocations. */'),
            'graph-ignore-core-pin':('if (refs == expected) return true;',
                                     'if (object_dynamic_cast(object, TYPE_LQ_TCG_ARM_CORE) || refs == expected) return true;'),
            'graph-ignore-clock-pin':('return core_ref_ready(object, 2) ? 0 : -EBUSY; /* parent + input-clock list */',
                                      'return 0; /* Deliberately ignore an external input-clock pin. */'),
            'graph-keep-devices':('object_unref(OBJECT(devices[i]));','/* Deliberately retain embedded devices. */'),
            'graph-keep-container':('*slot = NULL;\n    object_unref(OBJECT(core));',
                                     '*slot = NULL;\n    /* Deliberately retain the caller container reference. */'),
        }[args.control]
        if text.count(anchor)!=1:raise ValueError('control anchor not unique')
        source=dist/'core-control.c';source.write_text(text.replace(anchor,replacement,1))
    as_glue=own/'arm_address_space.inc'
    if args.control.startswith('as-'):
        anchor,replacement={
            'as-keep-listener':('memory_listener_unregister(&slot->tcg_as_listener);','/* Deliberately retain listener. */'),
            'as-skip-commit':('process_queued_cpu_work(cpu);','/* Deliberately retain queued slot access. */'),
            'as-early-completion':('call_rcu(receipt, lq_tcg_as_complete, rcu);','lq_tcg_as_complete(receipt);'),
        }[args.control]
        text=as_glue.read_text()
        if text.count(anchor)!=1:raise ValueError('AS control anchor not unique')
        as_glue=dist/'as-control.inc';as_glue.write_text(text.replace(anchor,replacement,1))
    native_unit=dist/'physmem-composed.c'
    native_unit.write_text('#include "'+native_paths['system/physmem.c'].as_posix()+'"\n'
                           '#include "'+as_glue.as_posix()+'"\n')
    tb_glue=own/'arm_retire_tcg.inc'
    if args.control=='cpu-skip-flush':
        text=tb_glue.read_text();anchor='do_tb_flush(cpu, RUN_ON_CPU_HOST_INT(before));'
        if text.count(anchor)!=1:raise ValueError('TB flush control anchor not unique')
        tb_glue=dist/'tb-control.inc';tb_glue.write_text(text.replace(anchor,'/* Deliberately retain translated state. */',1))
    tb_unit=dist/'tb-composed.c'
    tb_unit.write_text('#include "'+native_paths['accel/tcg/tb-maint.c'].as_posix()+'"\n'
                       '#include "'+tb_glue.as_posix()+'"\n')
    fixture=Path(__file__).with_name('tcg-arm-core-test.c')
    if args.control=='fiber-skip-stop':
        text=fixture.read_text();anchor='lqemu_inproc_vcpu_prepare_stop();'
        if text.count(anchor)!=1:raise ValueError('fiber stop anchor not unique')
        fixture=dist/'fixture-control.c';fixture.write_text(text.replace(anchor,'/* Deliberately omit cooperative stop. */',1))
    runtime=own/'runtime_shutdown.c'
    if args.control.startswith('runtime-'):
        anchor,replacement={
            'runtime-skip-join':('int stopped = lqemu_rcu_stop_callbacks_prepared(lqemu_tcg_prepare_release);','int stopped = 1; /* Deliberately skip RCU join. */'),
            'runtime-skip-code':('progress.code_bytes = lqemu_tcg_release_code();','progress.code_bytes = 1; /* Deliberately retain executable code. */'),
            'runtime-skip-contexts':('progress.context_bytes = lqemu_tcg_release_contexts();','progress.context_bytes = 1; /* Deliberately retain contexts. */'),
        }[args.control]
        text=runtime.read_text()
        if text.count(anchor)!=1:raise ValueError('runtime anchor not unique')
        runtime=dist/'runtime-control.c';runtime.write_text(text.replace(anchor,replacement,1))
    mapping=own/'arm_map.c'
    if args.control in ('map-early-completion','map-no-receipt'):
        text=mapping.read_text()
        anchor,replacement={
            'map-early-completion':('int result = lq_tcg_arm_map_destroy(map);',
                                     'qatomic_set(&receipt->state, 2); /* Deliberately complete before views retire. */\n    int result = lq_tcg_arm_map_destroy(map);'),
            'map-no-receipt':('if (receipt && qatomic_fetch_dec(&receipt->pending) == 1)',
                              'if (false && receipt && qatomic_fetch_dec(&receipt->pending) == 1)'),
        }[args.control]
        if text.count(anchor)!=1:raise ValueError('map receipt anchor not unique')
        mapping=dist/'mapping-control.c';mapping.write_text(text.replace(anchor,replacement,1))
    tlb_glue=own/'arm_map_fault.inc'
    tlb_unit=dist/'tlb-composed.c'
    tlb_unit.write_text('#include "'+native_paths['target/arm/tcg/tlb_helper.c'].as_posix()+'"\n'
                        '#include "'+tlb_glue.as_posix()+'"\n')
    restore=own/'arm_restore_cpu.c'
    if args.control.startswith('restore-'):
        anchor,replacement={
            'restore-skip-regs':('memcpy(env->regs, s->regs, sizeof(env->regs));','/* Deliberately retain changed registers. */'),
            'restore-skip-fpscr':('vfp_set_fpscr(env, s->fpscr);','/* Deliberately retain changed FPSCR. */'),
            'restore-skip-mpu':('memcpy(env->pmsav7.drbar, s->mpu_base, s->mpu_regions * sizeof(uint32_t));','/* Deliberately retain changed MPU bases. */'),
            'restore-early-mutate':('if (!cpu_work_list_empty(cpu)) return -EBUSY;',
                                   'if (!cpu_work_list_empty(cpu)) return -EBUSY;\n    system->cpu->env.regs[0] ^= 1; /* Deliberately mutate before validation. */'),
        }[args.control]
        text=restore.read_text()
        if text.count(anchor)!=1:raise ValueError('restore anchor not unique')
        restore=dist/'restore-control.c';restore.write_text(text.replace(anchor,replacement,1))
    aggregate=own/'arm_restore.c'
    core_aggregate=own/'arm_restore_core.c'
    profile_source=own/'arm_core_chip.c'
    if args.control.startswith('profile-'):
        anchor,replacement={
            'profile-clock':('config.reset_hz,config.external_irqs,config.priority_bits','16000000,config.external_irqs,config.priority_bits'),
            'profile-irqs':('config.reset_hz,config.external_irqs,config.priority_bits','config.reset_hz,96,config.priority_bits'),
            'profile-priority':('config.reset_hz,config.external_irqs,config.priority_bits','config.reset_hz,config.external_irqs,4'),
            'profile-old':('if (config.format<3) return -EPROTONOSUPPORT;','/* deliberately permit incomplete old metadata */'),
            'profile-early-graph':('int status=lq_tcg_arm_core_config_image(image,size,&config);',
                'LqTcgArmCoreConfig premature={"cortex-m4f",16000000,96,4};\n    lq_tcg_arm_core_realize(core,&premature,NULL);\n    int status=lq_tcg_arm_core_config_image(image,size,&config);'),
        }[args.control]
        text=profile_source.read_text()
        if text.count(anchor)!=1:raise ValueError('profile control anchor not unique')
        profile_source=dist/'profile-control.c';profile_source.write_text(text.replace(anchor,replacement,1))
    if args.control.startswith('core-'):
        anchor,replacement={
            'core-skip-cpu':('lq_tcg_arm_restore_cpu_plan_commit(runner,&plan->cpu);','/* deliberately retain changed CPU */'),
            'core-skip-timer':('status = lq_tcg_ptimer_core_restore(route,&plan->controllers.bound_timer,&deferred,true);','status = 0; /* deliberately retain changed timer */'),
            'core-skip-dwt':('dwt->count = plan->controllers.dwt_count;','/* deliberately retain changed DWT count */'),
            'core-early-notify':('deferred.changed = NULL;','deferred.changed = target.changed;'),
            'core-early-cpu':('status = lq_tcg_arm_snapshot_state(runner,buf,size,plan);','system->cpu->env.regs[0] ^= 1;\n    status = lq_tcg_arm_snapshot_state(runner,buf,size,plan);'),
            'core-ignore-frontier':('if (!route->host.events || route->host.events->now != frontier.edge_ps) return -EXDEV;','/* deliberately permit unsynchronized queue */'),
            'core-allow-service':('if (plan->control_requests ||','if (false ||'),
        }[args.control]
        text=core_aggregate.read_text()
        if text.count(anchor)!=1:raise ValueError('core restore control anchor not unique')
        core_aggregate=dist/'core-restore-control.c';core_aggregate.write_text(text.replace(anchor,replacement,1))
    irq_glue=own/'arm_restore_irq.inc'
    ptimer_glue=own/'arm_restore_ptimer.inc'
    if args.control.startswith('state-') and args.control!='state-allow-warp':
        original,anchor,replacement={
            'state-ignore-hold':(own/'arm_core.c',' || lq_tcg_clock_warp_held()',''),
            'state-leave-irq':(own/'arm_core.c','qemu_set_irq(system->nvic.excpout, 0);','/* Deliberately retain old CPU HARD input. */'),
            'state-skip-irq':(irq_glue,'s->vectors[i] = (VecInfo)', 'if (false) s->vectors[i] = (VecInfo)'),
            'state-skip-timer':(aggregate,'lq_tcg_arm_restore_ptimer_commit(systick->ptimer, &plan->controllers);','/* Deliberately retain the changed native timer. */'),
            'state-skip-dwt':(aggregate,'dwt->count = plan->controllers.dwt_count;', '/* Deliberately retain changed DWT count. */'),
            'state-allow-bound':(ptimer_glue,'core_find(s) || ',''),
            'state-allow-fraction':(aggregate,'!plan->temporal.exact_ns_origin || ',''),
            'state-early-cpu':(aggregate,'for (unsigned i = NVIC_INTERNAL_VECTORS;', 'system->cpu->env.regs[0] ^= 1; /* Deliberately write before final checks. */\n    for (unsigned i = NVIC_INTERNAL_VECTORS;'),
        }[args.control]
        text=original.read_text()
        if text.count(anchor)!=1:raise ValueError('state control anchor not unique')
        changed=dist/('state-control'+original.suffix);changed.write_text(text.replace(anchor,replacement,1))
        if original==own/'arm_core.c':source=changed
        elif original==aggregate:aggregate=changed
        elif original==irq_glue:irq_glue=changed
        else:ptimer_glue=changed
    nvic_unit=dist/'nvic-composed.c'
    nvic_unit.write_text('#include "'+native_paths['hw/intc/armv7m_nvic.c'].as_posix()+'"\n'
                         '#include "'+(own/'arm_snapshot_irq.inc').as_posix()+'"\n'
                         '#include "'+irq_glue.as_posix()+'"\n')
    wire_source=own/'ptimer_snapshot_wire.c'
    dwt_source=own/'arm_dwt_clock.c'
    temporal_source=own/'arm_snapshot_temporal.c'
    if args.control.startswith('bound-'):
        selected,anchor,replacement={
            'bound-wire-reserved':(wire_source,'if (ldl_be_p(p + 108)) return -EBADMSG;','/* deliberately ignore reserved bytes */'),
            'bound-ignore-dwt':(dwt_source,'if (timer && lq_tcg_ptimer_core_find(timer))','if (false)'),
            'bound-allow-native':(aggregate,'if (plan->controllers.core_timer) return -ENOTSUP;','/* deliberately permit wrong native transaction */'),
            'bound-ignore-phase':(temporal_source,'t->probe_next_ps - t->probe_ps != 1000','false'),
        }[args.control]
        text=selected.read_text()
        if text.count(anchor)!=1:raise ValueError('bound control anchor not unique')
        changed=dist/('bound-'+selected.name);changed.write_text(text.replace(anchor,replacement,1))
        if selected==wire_source:wire_source=changed
        elif selected==dwt_source:dwt_source=changed
        elif selected==temporal_source:temporal_source=changed
        else:aggregate=changed
    dwt_unit=dist/'dwt-composed.c'
    dwt_unit.write_text('#include "qemu/osdep.h"\n#include "arm_dwt_clock.h"\n'
                        '#define qemu_clock_get_ns(id) lq_tcg_arm_dwt_clock(s,id)\n'
                        '#include "'+native_paths['hw/misc/armv7m_dwt.c'].as_posix()+'"\n')
    ptimer_unit=dist/'ptimer-composed.c'
    ptimer_input=own/'ptimer_owned.c' if args.owned_ptimer else native_paths['hw/core/ptimer.c']
    includes=['qemu/osdep.h','hw/ptimer.h','migration/vmstate.h','qemu/host-utils.h',
              'exec/replay-core.h','sysemu/cpu-timers.h','sysemu/qtest.h','block/aio.h',
              'hw/clock.h','qemu/main-loop.h','ptimer_core.h']
    prefix=''.join('#include "'+h+'"\n' for h in includes)
    prefix+='static int64_t lq_ptimer_core_clock(ptimer_state *, QEMUClockType);\n'
    prefix+='static void lq_ptimer_core_mod(ptimer_state *, int64_t);\n'
    prefix+='static void lq_ptimer_core_del(ptimer_state *);\nstatic void lq_ptimer_core_free(ptimer_state *);\n'
    macros={'qemu_clock_get_ns(id)':'lq_ptimer_core_clock(s,id)',
            'timer_mod(timer,expires)':'lq_ptimer_core_mod(s,expires)',
            'timer_del(timer)':'lq_ptimer_core_del(s)','timer_free(timer)':'lq_ptimer_core_free(s)',
            'vmstate_ptimer':'lq_retained_vmstate_ptimer'}
    prefix+=''.join('#define '+k+' '+v+'\n' for k,v in macros.items())
    prefix+='#include "'+ptimer_input.as_posix()+'"\n'
    prefix+=''.join('#undef '+k.split('(')[0]+'\n' for k in macros)
    ptimer_unit.write_text(prefix+'#include "'+(own/'ptimer_core.inc').as_posix()+'"\n'
                          '#include "'+(own/'ptimer_snapshot.inc').as_posix()+'"\n'
                          '#include "'+ptimer_glue.as_posix()+'"\n')
    clock_glue=own/'clock_capture.inc'
    clock_unit=dist/'clock-composed.c'
    clock_text=native_paths['accel/tcg/icount-common.c'].read_text()
    anchor='void icount_start_warp_timer(void)\n{'
    if clock_text.count(anchor)!=1:raise ValueError('native warp guard anchor not unique')
    if args.control!='state-allow-warp':clock_text=clock_text.replace(anchor,anchor+'\n    if (lq_tcg_clock_warp_held()) return;',1)
    clock_unit.write_text('#include "qemu/osdep.h"\n#include "clock_restore.h"\n'+clock_text+'\n'
                          '#include "'+clock_glue.as_posix()+'"\n'
                          '#include "'+(own/'clock_restore.inc').as_posix()+'"\n'
                          '#include "'+(own/'clock_idle.inc').as_posix()+'"\n')
    slice_source=own/'arm_slice.c'
    if args.control.startswith('slice-'):
        data=slice_source.read_text();anchor='icount_process_data(cpu);' if args.control=='slice-skip-process' else 'process_queued_cpu_work(cpu);'
        if data.count(anchor)!=1:raise ValueError('slice finish anchor not unique')
        slice_source=dist/'slice-control.c';slice_source.write_text(data.replace(anchor,'/* deliberately omit pair completion */'))
    instance_source=own/'arm_instance.c'
    if args.control.startswith('instance-') or args.control=='failed-owner-skip-as':
        data=instance_source.read_text()
        anchor,replacement={
            'failed-owner-skip-as':('status=lq_tcg_arm_core_retire_address_spaces(instance->core);','status=0; /* deliberately retain AS */'),
            'instance-skip-map-receipt':('if (!lq_tcg_arm_map_reclaimed(&instance->map_retirement))return -EAGAIN;','/* deliberately ignore pending map callbacks */'),
            'instance-early-cpu-release':('if (!lq_tcg_arm_core_cpu_reclaimed(instance->core))return -EAGAIN;','instance->cpu=NULL;instance->phase=LQ_ARM_INSTANCE_CPU_RELEASED;return -EAGAIN;'),
        }[args.control]
        if data.count(anchor)!=1:raise ValueError('instance control anchor not unique')
        instance_source=dist/'instance-control.c';instance_source.write_text(data.replace(anchor,replacement))
    if args.control.startswith('ops-'):
        data=instance_source.read_text()
        anchor,replacement={
            'ops-ignore-owner':('if(!owner(instance))return -EPERM;','/* deliberately omit instance owner guard */'),
            'ops-skip-watch':('status=lq_tcg_watchpoint(instance->cpu,address,size,access,on);','status=0; /* deliberately skip watchpoint forwarding */'),
            'ops-skip-invalidate':('status=lq_tcg_arm_invalidate(instance->cpu,address,size);','status=0; /* deliberately retain stale code */'),
            'ops-skip-load':('status=lq_tcg_arm_restore(&instance->runner,buffer,size);','status=0; /* deliberately skip native load */'),
        }[args.control]
        if data.count(anchor)!=1:raise ValueError('instance operation control anchor not unique')
        instance_source=dist/'instance-ops-control.c';instance_source.write_text(data.replace(anchor,replacement))
    engine_source=own/'arm_engine.c';registry_source=ROOT/'engine/cpu/src/engines.c'
    if args.control.startswith('api-'):
        selected,anchor,replacement={
            'api-ceil':(instance_source,'LqTime edge=after.now_ps;','LqTime edge; if(!lq_clock_edge(&after,0,&edge))return -ERANGE;'),
            'api-no-publish':(instance_source,'int published=lq_tcg_clock_publish_completed_single(cpu);','int published=0; /* deliberately drop the fractional tail */'),
            'api-version':(registry_source,'if(!name || version!=LQ_CPU_CHECKED_API_VERSION)return NULL;','version=LQ_CPU_CHECKED_API_VERSION;\n    if(!name)return NULL;'),
            'api-service':(engine_source,'if(status<0)return status;\n        c->run=','if(status<0)return status;\n        if(status==LQ_CPU_RUN_SERVICE){answer.has_stop=true;answer.result.stop=LQ_STOP_FAULT;status=0;}\n        c->run='),
            'api-close':(engine_source,'if(!status){g_free(cpu);*slot=NULL;}','if(!status || status==-EBUSY){g_free(cpu);*slot=NULL;}'),
            'api-idle-counter':(instance_source,'instance->io.cycles+=cycles;\n    if(!native)','instance->io.cycles+=cycles+1;\n    if(!native)'),
            'api-kick':(instance_source,'if(qatomic_read(&instance->runner.exit_requested))return -EAGAIN;','if(qatomic_read(&instance->runner.exit_requested) || qatomic_read(&cpu->exit_request))return -EAGAIN;'),
            'api-stop':(instance_source,'if(qatomic_read(&instance->runner.exit_requested))return -EAGAIN;','/* deliberately ignore the owned stop request */'),
        }[args.control]
        data=selected.read_text()
        if data.count(anchor)!=1:raise ValueError('checked provider control anchor not unique')
        changed=dist/('api-control-'+selected.name);changed.write_text(data.replace(anchor,replacement))
        if selected==engine_source:engine_source=changed
        elif selected==registry_source:registry_source=changed
        else:instance_source=changed
    runtime_source=own/'arm_runtime.c'
    if args.control.startswith('bridge-'):
        data=runtime_source.read_text()
        anchor,replacement={
            'bridge-copy':('memcpy(r->image,image,size);','memset(r->image,0,size);'),
            'bridge-owner':('if(r->owner!=qemu_get_thread_id())return -EPERM;','/* deliberately allow foreign owner calls */'),
            'bridge-reentry':('r->owner_closed || r->busy','r->owner_closed'),
        }[args.control]
        if data.count(anchor)!=1:raise ValueError('runtime bridge control anchor not unique')
        runtime_source=dist/'runtime-control.c';runtime_source.write_text(data.replace(anchor,replacement))
    if args.runtime_no_assertions:
        # Native QEMU forbids G_DISABLE_ASSERT. Suppress only this unit's
        # assertions after osdep so required lifecycle calls must still run.
        wrapper=dist/'runtime-no-assertions.c'
        wrapper.write_text('#include "qemu/osdep.h"\n#undef g_assert\n#define g_assert(condition) ((void)0)\n#include "'+runtime_source.as_posix()+'"\n')
        runtime_source=wrapper
    rr_glue=own/'runtime_empty.inc'
    if args.control.startswith('no-owner-'):
        data=rr_glue.read_text()
        name='done' if args.control=='no-owner-thread' else 'begin'
        start=data.index('int lq_tcg_empty_io_cleanup_'+name+'(');end=data.index('\n}\n',start)+3
        body=data[start:end]
        anchor,replacement={
            'no-owner-graph':('lq_tcg_runtime_live_graphs()','false'),
            'no-owner-thread':('if(empty_io_thread!=qemu_get_thread_id())return -EPERM;','/* deliberately accept another IO thread */'),
            'no-owner-history':('qatomic_read(&lq_rcu_fiber_started) || rr_kick_vcpu_timer ||','/* deliberately ignore previous owner */'),
        }[args.control]
        if body.count(anchor)!=1:raise ValueError('empty IO control anchor not unique')
        rr_glue=dist/'empty-io-control.inc';rr_glue.write_text(data[:start]+body.replace(anchor,replacement)+data[end:])
    rr_unit=dist/'rr-empty-composed.c'
    rr_unit.write_text('#define tcg_cpu_exec lq_tcg_arm_runtime_exec\n#include "'+native_paths['accel/tcg/tcg-accel-ops-rr.c'].as_posix()+'"\n#undef tcg_cpu_exec\n#include "'+rr_glue.as_posix()+'"\n')
    gdb_unit=dist/'gdb-composed.c'
    gdb_unit.write_text('#include "'+native_paths['gdbstub/gdbstub.c'].as_posix()+'"\n#include "'+(own/'registers.inc').as_posix()+'"\n')
    arm_gdb_unit=dist/'arm-gdb-composed.c'
    arm_gdb_text=native_paths['target/arm/gdbstub.c'].read_text()
    stub='static int arm_gdb_set_m_systemreg(CPUState *cs, uint8_t *buf, int reg)\n{\n    return 0; /* TODO */\n}'
    if arm_gdb_text.count(stub)!=1:raise ValueError('native ARM system setter anchor not unique')
    arm_gdb_unit.write_text(arm_gdb_text.replace(stub,'#include "'+(own/'arm_system_gdb.inc').as_posix()+'"'))
    units=[fixture,source,runtime,engine_source,registry_source,mapping,restore,aggregate,core_aggregate,profile_source,ROOT/'engine/chips/src/chip.c',ROOT/'engine/chips/src/chip_cpu.c',wire_source,dwt_source,temporal_source,ROOT/'engine/core/src/events.c',slice_source,instance_source,runtime_source]+[


        own/n for n in ['prepared_run.c','host_io.c','exit_gate.c','arm_run.c','arm_irq.c','arm_reset.c','arm_snapshot.c','arm_snapshot_cpu.c','arm_snapshot_envelope.c','clock_wire.c','arm_snapshot_controllers.c','arm_snapshot_state.c','clock_translate.c','debug_memory.c','debug_points.c','arm_system.c']]+[native_unit,tb_unit,tlb_unit,clock_unit,nvic_unit,ptimer_unit,dwt_unit,rr_unit,gdb_unit,arm_gdb_unit]
    inputs={p:p.read_bytes() for p in units+[own/n for n in [
        'arm_core.h','prepared_run.h','host_io.h','exit_gate.h','arm_run.h','arm_irq.h','arm_reset.h',
        'registers.h','registers.inc','debug_memory.h','debug_points.h','arm_system.h','arm_system_gdb.inc','arm_runtime.h','runtime_empty.h','arm_address_space.h','arm_retire_tcg.h','runtime_shutdown.h','arm_map.h','arm_restore_cpu.h','arm_snapshot_internal.h','arm_snapshot.h','arm_snapshot_cpu.h','clock_wire.h','clock_capture.h','arm_restore.h','arm_snapshot_state.h','arm_snapshot_controllers.h','arm_snapshot_temporal.h','clock_restore.h','clock_idle.h','ptimer_core.h','ptimer_snapshot.h','arm_dwt_clock.h']]+[Path(__file__),Path(__file__).with_name('tcg-arm-restore-cpu-test.inc'),Path(__file__).with_name('tcg-arm-restore-state-test.inc'),Path(__file__).with_name('tcg-arm-bound-snapshot-test.inc'),Path(__file__).with_name('tcg-arm-restore-core-test.inc'),irq_glue,ptimer_glue,own/'arm_snapshot_irq.inc',own/'ptimer_core.inc',own/'ptimer_snapshot.inc',own/'clock_restore.inc',own/'clock_idle.inc',ROOT/'engine/core/include/lqemu/events.h',ROOT/'engine/core/include/lqemu/time.h',as_glue,tb_glue,tlb_glue,clock_glue,rr_glue,own/'runtime_empty.inc',Path(__file__).with_name('tcg-arm-empty-runtime-test.inc'),Path(__file__).with_name('tcg-arm-runtime-test.inc'),*native_paths.values()]}
    ops_test=Path(__file__).with_name('tcg-arm-instance-ops-test.inc');inputs[ops_test]=ops_test.read_bytes()
    inputs[ROOT/'engine/cpu/include/lqemu/cpu_checked.h']=(ROOT/'engine/cpu/include/lqemu/cpu_checked.h').read_bytes()
    for p in (ROOT/'engine/cpu/include/lqemu/cpu_clock.h',own/'clock_frequency.h',own/'clock_frequency.inc',Path(__file__).with_name('tcg-arm-frequency-test.inc')):inputs[p]=p.read_bytes()
    public_test=Path(__file__).with_name('tcg-arm-engine-test.inc');inputs[public_test]=public_test.read_bytes()
    inputs[own/'arm_instance.c']=(own/'arm_instance.c').read_bytes()
    inputs[own/'arm_engine.c']=(own/'arm_engine.c').read_bytes()
    inputs[ROOT/'engine/cpu/src/engines.c']=(ROOT/'engine/cpu/src/engines.c').read_bytes()
    inputs[own/'arm_runtime.c']=(own/'arm_runtime.c').read_bytes()
    compiled=[];commands=[]
    for p,data in descriptor_inputs.items():
        if p.read_bytes()!=data:raise ValueError('descriptor input changed during generation')
    inputs.update(descriptor_inputs)
    inputs.update({p:p.read_bytes() for p in [*generated_descriptors,own/'arm_core_chip.h',
        ROOT/'engine/chips/include/lqemu/chip.h',ROOT/'engine/chips/include/lqemu/chip_cpu.h',
        Path(__file__).with_name('tcg-arm-chip-config-test.inc')]})
    if args.owned_ptimer:
        owned_api=dist/'api/hw/ptimer.h';owned_api.parent.mkdir(parents=True,exist_ok=True)
        owned_api.write_bytes((own/'ptimer_owned.h').read_bytes())
        inputs.update({p:p.read_bytes() for p in [ptimer_input,own/'ptimer_owned.h',owned_api]})
    inputs.update({p:p.read_bytes() for p in (own/'arm_slice.h',own/'arm_slice.c',ROOT/'engine/cpu/include/lqemu/cpu.h')})
    inputs.update({p:p.read_bytes() for p in (own/'io_admission.h',own/'io_admission.inc',own/'arm_io_admission.h',
        own/'arm_service_cpu.inc',ROOT/'engine/cpu/include/lqemu/cpu_io_admission.h')})
    inputs.update({p:p.read_bytes() for p in (own/'arm_instance.h',own/'arm_instance.c',Path(__file__).with_name('tcg-arm-instance-test.inc'))})
    inputs.update({p:p.read_bytes() for p in (own/'arm_core.c',Path(__file__).with_name('tcg-arm-empty-rollback-test.inc'),Path(__file__).with_name('tcg-arm-failed-owner-test.inc'))})
    for name in ('lqemu-stop-protocol.inc','lqemu-cpu-debug-stop.inc','tcg-accel-ops.h','tcg-accel-ops-rr.h'):
        path=native_paths['accel/tcg/tcg-accel-ops-rr.c'].with_name(name);inputs[path]=path.read_bytes()
    pair_header=native_paths['accel/tcg/icount-common.c'].with_name('tcg-accel-ops-icount.h')
    inputs[pair_header]=pair_header.read_bytes()
    rational_header=pair_header.with_name('lqemu-rational-clock.inc');inputs[rational_header]=rational_header.read_bytes()
    helper=Path(__file__).with_name('test_owned_runner.py');inputs[helper]=helper.read_bytes()
    frozen={str(p):hashlib.sha256(data).hexdigest() for p,data in inputs.items()}
    (dist/'prebuild-sources.json').write_text(json.dumps(frozen,indent=2))
    with zipfile.ZipFile(dist/'prebuild-sources.zip','w',zipfile.ZIP_DEFLATED) as archive:
        for index,(path,data) in enumerate(inputs.items()):archive.writestr(str(index),data)
    (dist/'prebuild-source-members.json').write_text(json.dumps({str(p):str(i) for i,p in enumerate(inputs)},indent=2))
    for i,path in enumerate(units):
        obj=dist/f'unit-{i}.obj'
        special={rr_unit:'accel/tcg/tcg-accel-ops-rr.c',gdb_unit:'gdbstub/gdbstub.c',arm_gdb_unit:'target/arm/gdbstub.c'}
        unit_entry=next(e for e in entries if e.get('output','').replace('\\','/')==native_sources[special[path]]['object']) if path in special else entry
        command=list(unit_entry.get('arguments') or shlex.split(unit_entry['command']))
        if args.owned_ptimer:command[1:1]=['-iquote',str(dist/'api')]
        if path in (fixture,ROOT/'engine/chips/src/chip.c',ROOT/'engine/chips/src/chip_cpu.c'):
            # The accepted cputlb unit embeds an earlier owned reader. Keep its
            # symbols untouched and bind only the new profile consumer to v3.
            command[1:1]=['-Dlq_chip_'+name+'=lq_tcg_profile_chip_'+name for name in
                           ('word','count','record','string','name','open')]
        if path==registry_source:command[1:1]=['-DLQEMU_WITH_TCG_ARM_CHECKED']
        if path==arm_gdb_unit:command[1:1]=['-iquote',str(native_paths['target/arm/gdbstub.c'].parent)]
        if path==clock_unit:command[1:1]=['-iquote',str(native_paths['accel/tcg/icount-common.c'].parent)]
        command[1:1]=['-I'+str(ROOT/'engine/cpu/include'),'-I'+str(ROOT/'engine/core/include'),'-I'+str(ROOT/'engine/chips/include'),'-I'+str(own),'-I'+str(dist)]
        for flag,value in [('-c',str(path)),('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))]:
            if flag in command:command[command.index(flag)+1]=value
        subprocess.run(command,cwd=entry['directory'],check=True);compiled.append(obj);commands.append(command)
    main_obj=[p for p in objects if p.endswith('system_main.c.obj')]
    if len(main_obj)!=1:raise ValueError('main not unique')
    old_physmem=native_sources['system/physmem.c']['object']
    old_tb=native_sources['accel/tcg/tb-maint.c']['object']
    objects[objects.index(main_obj[0])]=str(compiled[0])
    old_tlb=native_sources['target/arm/tcg/tlb_helper.c']['object']
    old_clock=native_sources['accel/tcg/icount-common.c']['object']
    old_nvic=native_sources['hw/intc/armv7m_nvic.c']['object']
    old_ptimer=native_sources['hw/core/ptimer.c']['object']
    replacements={old_physmem:native_unit,old_tb:tb_unit,old_tlb:tlb_unit,
                  old_clock:clock_unit,old_nvic:nvic_unit,old_ptimer:ptimer_unit,
                  native_sources['hw/misc/armv7m_dwt.c']['object']:dwt_unit,native_sources['accel/tcg/tcg-accel-ops-rr.c']['object']:rr_unit,
                  native_sources['gdbstub/gdbstub.c']['object']:gdb_unit,native_sources['target/arm/gdbstub.c']['object']:arm_gdb_unit}
    for old,path in replacements.items():objects[objects.index(old)]=str(compiled[units.index(path)])
    objects += [str(obj) for path,obj in zip(units[1:],compiled[1:]) if path not in replacements.values()]
    rsp=dist/'core.rsp';rsp.write_text(' '.join(shlex.quote(p) for p in objects))
    block=re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',(base/'build.ninja').read_text(),re.M)
    flags=shlex.split(re.search(r'^ LINK_ARGS = (.+)$',block[1],re.M)[1])
    link_map=dist/'core-test.map'
    exe=dist/'core-test.exe';link=['cc','-m64','@'+str(rsp),*flags,'-Wl,--wrap=tcg_cpu_exec',
                                 '-Wl,--wrap=icount_prepare_for_run','-Wl,--wrap=icount_process_data',
                                 '-Wl,--wrap=lq_tcg_host_region_ops',
                                 '-Wl,--wrap=sysbus_realize','-Wl,--wrap=qdev_prop_set_string','-Wl,--wrap=object_property_set_bool',
                                 '-Wl,--wrap=g_free','-Wl,--wrap=qemu_vfree','-Wl,--wrap=rcu_unregister_thread','-Wl,--wrap=qemu_thread_create','-Wl,--wrap=qemu_thread_join','-Wl,--wrap=vmstate_load_state',
                                 '-Wl,--wrap=arm_cpu_tlb_fill_align','-Wl,--defsym=__wrap_arm_cpu_tlb_fill_align=lq_tcg_arm_map_tlb_fill',
                                 '-Wl,-Map,'+str(link_map),'-o',str(exe)]
    subprocess.run(link,cwd=base,check=True)
    if any(obj in link_map.read_text() for obj in (main_obj[0],*replacements)):
        raise ValueError('replaced native object still linked')
    for p in base.glob('*.dll'):shutil.copy2(p,dist/p.name)
    runs=[]
    cases=[(clock,args.run_transaction,args.failed_stage) for clock in ('legacy','rational')]
    if args.compare_prepared:cases=[(clock,mode,args.failed_stage) for mode in (False,True) for clock in ('legacy','rational')]
    if args.failed_matrix:cases=[(clock,False,stage) for stage in range(5,12) for clock in ('legacy','rational')]
    cases=[(*case,False) for case in cases]
    if args.empty_matrix:cases=[(clock,False,5,retry) for retry in (False,True) for clock in ('legacy','rational')]
    if args.runtime_failures or args.public_failures:cases=[(clock,False,stage,False) for stage in range(1,12) for clock in ('legacy','rational')]
    if args.public_rational:cases=[case for case in cases if case[0]=='rational']
    for clock,transaction,stage,empty_retry in cases:
        command=[str(exe),'-M','lqemu-core-probe','-S','-nodefaults','-display','none',
                 '-monitor','none','-serial','null','-accel','tcg,thread=single',
                 '-icount','shift=0,align=off,sleep=off']
        timed_out=False
        try:
            run=subprocess.run(command,cwd=base,env=dict(os.environ,LASECSIMUL_LQEMU_CLOCK=clock,
                           LASECSIMUL_LQEMU_CORE_RUN_TRANSACTION=str(int(transaction)),
                           LASECSIMUL_LQEMU_CORE_INSTANCE=str(int(args.instance)),
                           LASECSIMUL_LQEMU_CORE_EMPTY_ROLLBACK=str(int(args.rollback_empty)),
                           LASECSIMUL_LQEMU_CORE_FAILED_OWNER=str(int(args.failed_owner)),
                           LASECSIMUL_LQEMU_CORE_FAILED_STAGE=str(stage),
                           LASECSIMUL_LQEMU_CORE_RUNTIME_BRIDGE=str(int(args.runtime_bridge)),
                           LASECSIMUL_LQEMU_RUNTIME_OPERATIONS=str(int(args.runtime_operations)),
                           LASECSIMUL_LQEMU_PUBLIC_ENGINE=str(int(args.public_engine)),
                           LASECSIMUL_LQEMU_PUBLIC_FREQUENCY=str(int(args.public_frequency)),
                           LASECSIMUL_LQEMU_PUBLIC_HZ=str(args.public_hz or 16000000),
                           LASECSIMUL_LQEMU_RUNTIME_FAILURE=str(stage if (args.runtime_failures or args.public_failures) else 0),
                           LASECSIMUL_LQEMU_CORE_EMPTY_RUNTIME=str(int(args.empty_runtime)),
                           LASECSIMUL_LQEMU_CORE_EMPTY_RETRIES=str(int(empty_retry)),
                           LASECSIMUL_LQEMU_CORE_EMPTY_STARTED=str(int(args.empty_reject_started)),
                           LASECSIMUL_LQEMU_CORE_RETIRE=str(int(retire)),
                           LASECSIMUL_LQEMU_CORE_RETIRE_AS=str(int(retire_as)),
                           LASECSIMUL_LQEMU_CORE_OWNER_FIBER=str(int(args.owner_fiber)),
                           LASECSIMUL_LQEMU_CORE_RETIRE_TRACE=str(int(args.retire_cpu)),
                           LASECSIMUL_LQEMU_CORE_CPU_DEBUG_SEED=str(int(args.retire_cpu and not args.no_debug_seed)),
                           LASECSIMUL_LQEMU_CORE_DISPOSE_GRAPH=str(int(args.dispose_graph)),
                           LASECSIMUL_LQEMU_CORE_DISPOSE_TRACE=str(int(args.dispose_graph)),
                           LASECSIMUL_LQEMU_CORE_RETIRE_CPU=str(int(args.retire_cpu)),
                           LASECSIMUL_LQEMU_CORE_SNAPSHOT_BOUND=str(int(args.snapshot_bound)),
                           LASECSIMUL_LQEMU_CORE_RESTORE_CORE=str(int(args.restore_core)),
                           LASECSIMUL_LQEMU_CORE_CHIP_CONFIG=str(int(args.chip_config)),
                           LASECSIMUL_LQEMU_CORE_RELEASE_RUNTIME=str(int(args.release_runtime)),
                           LASECSIMUL_LQEMU_CORE_OWNED_MAPPINGS=str(int(args.owned_mappings)),
                           LASECSIMUL_LQEMU_CORE_RESTORE_CPU=str(int(args.restore_cpu)),
                           LASECSIMUL_LQEMU_CORE_RESTORE_STATE=str(int(args.restore_state)),
                           **{name:str(int(args.release_runtime)) for name in (
                               'LASECSIMUL_LQEMU_DRAIN_THROUGH_IO','LASECSIMUL_LQEMU_IO_CLEANUP',
                               'LASECSIMUL_LQEMU_RCU_STOP','LASECSIMUL_LQEMU_TCG_RELEASE',
                               'LASECSIMUL_LQEMU_CPU_TCG_RELEASE','LASECSIMUL_LQEMU_TCG_CONTEXT_RELEASE',
                               'LASECSIMUL_LQEMU_RCU_SELFTEST','LASECSIMUL_LQEMU_TCG_CONTEXT_SELFTEST')},
                           **{name:'0' for name in ('LASECSIMUL_LQEMU_CPU_AS_RELEASE',
                               'LASECSIMUL_LQEMU_CPU_UNREALIZE','LASECSIMUL_LQEMU_ARM_MPU_RELEASE')}),
                           capture_output=True,text=True,timeout=30)
        except subprocess.TimeoutExpired as error:
            timed_out=True
            as_text=lambda value:value.decode(errors='replace') if isinstance(value,bytes) else (value or '')
            run=subprocess.CompletedProcess(command,-1,as_text(error.stdout),as_text(error.stderr))
        output=run.stdout+run.stderr
        marker=re.search(r'ARM core: checks=(\d+) constructed=1 legacy-board=0 rejected=5 guest=(\d+) mmio=4 irq=1 reset=1 retained=([01])',output)
        fault={'api-ceil':'public_api->idle(public_cpu,2,&bounded)==0 && bounded.cycles==2 && !bounded.wakeup','api-no-publish':'lq_clock_compare(&phase.own,&phase.global)==0','api-version':'!lq_cpu_engine("tcg-arm") && !lq_cpu_engine_checked("tcg-arm",1)','api-service':'public_api->run(public_cpu,1,&service)==LQ_CPU_RUN_SERVICE && !service.has_stop','api-close':'public_cpu && (status==-EAGAIN || status==-EBUSY)','api-idle-counter':'public_cycles()==cycles+bounded.cycles && (uint64_t)icount_get_raw()==raw_before','api-kick':'idle_status==0 && idle.cycles<=64 && idle.cycles && idle.wakeup','api-stop':'public_api->idle(public_cpu,64,&stopped)==-EAGAIN && stopped.cycles==123 && stopped.wakeup','ops-ignore-owner':'lq_tcg_arm_instance_get_reg(opaque,0,&value,&bits)==-EPERM','ops-skip-watch':'count<=expected','ops-skip-invalidate':'ops_reg(0,32)==9','ops-skip-load':'lq_tcg_arm_instance_load(in,bad,needed)==-EBADMSG && ops_reg(0,32)==0xaa','bridge-copy':'lq_tcg_arm_runtime_start(r)==0 && !bql_locked()','bridge-owner':'(intptr_t)qemu_thread_join(&foreign)==-EPERM','bridge-reentry':'lq_tcg_arm_runtime_call(r,runtime_never_call,NULL)==-EBUSY','no-owner-graph':'lq_tcg_empty_io_cleanup_begin()==-EBUSY && !lq_tcg_runtime_closing()','no-owner-thread':'(intptr_t)foreign_result==-EPERM && !lqemu_inproc_io_cleanup_synchronized()','no-owner-history':'lq_tcg_empty_io_cleanup_begin()==-EBUSY','failed-cpu-allow-incomplete':'lq_tcg_arm_instance_prepare_failed(instance)==-ENOTSUP','failed-cpu-no-unregister':'!first_cpu && !qdev_is_realized(DEVICE(cpu)) && !cpu->tb_jmp_cache','failed-owner-keep-ptimer':'!system->systick[M_REG_NS].ptimer && qatomic_read(&observed_free[25])==(failed_ptimer?1:0)','failed-owner-keep-dwt-clock':'!system->dwt.cpuclk->callback','failed-owner-keep-dwt-region':'QTAILQ_EMPTY(&system->container.subregions)','failed-owner-keep-memory':'!lq_tcg_arm_core_memory(core)->container','failed-owner-keep-clock':'!system->systick[M_REG_NS].cpuclk->callback && !system->systick[M_REG_NS].refclk->callback','failed-owner-keep-prepare':'!OBJECT(system)->parent && !DEVICE(system)->parent_bus && !DEVICE(&system->nvic)->parent_bus','failed-owner-skip-as':'!cpu->as && !cpu->cpu_ases && !cpu->cpu_ases_count','registered-keep-normal-timers':'qatomic_read(&observed_free[19+i])==(empty_rollback_mode?2:1)','registered-early-receipt':'lq_tcg_arm_instance_rollback_registered(&failed)==-EAGAIN && failed','registered-skip-unregister':'!first_cpu && !cpu->tb_jmp_cache && !lqemu_vmstate_opaque_entries(cpu)','registered-keep-timers':'!system->cpu->gt_timer[i] && qatomic_read(&observed_free[19+i])==1','unstarted-ignore-cpu-pin':'!qatomic_read(&observed_free[7]) && system->cpu==ARM_CPU(allocated)','unstarted-ignore-realize-marker':'lq_tcg_arm_instance_rollback_unstarted(&failed)==-ENOTSUP && failed','empty-early-runtime':'lq_tcg_arm_instance_realize(blocked,&error)==-EBUSY','empty-keep-nodes':'!OBJECT(system)->parent && !DEVICE(system)->parent_bus','instance-skip-map-receipt':'lq_tcg_arm_instance_try_dispose(&instance)==-EAGAIN','instance-early-cpu-release':'qatomic_read(&observed_free[0])==1','slice-skip-process':'pair_prepares==prepared+1 && pair_finishes==finished+1','slice-skip-work':'slice_work==1','wrong-model':'object_get_typename','double-clock':'now==origin+',
               'keep-timer':'qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL)<0',
               'keep-clock':'!system->dwt.cpuclk->callback',
               'open-gate':'lq_tcg_arm_core_quiesce_devices(core,&runner)==-EBUSY',
               'keep-bus':'!qdev_is_realized(devices[i]) && !devices[i]->parent_bus && !OBJECT(devices[i])->parent',
               'as-keep-listener':'!slot->tcg_as_listener.address_space',
               'as-skip-commit':'cpu_work_list_empty(cpu)',
               'as-early-completion':'!lq_tcg_arm_core_address_spaces_reclaimed(core)',
               'fiber-skip-stop':'fiber_returned && lqemu_inproc_vcpu_exited() && !current_cpu && !bql_locked()',
               'cpu-skip-flush':'tb_ctx.tb_flush_count',
               'cpu-keep-registration':'!first_cpu && !qdev_is_realized(DEVICE(cpu)) && !cpu->tb_jmp_cache',
               'cpu-early-completion':'!lq_tcg_arm_core_cpu_reclaimed(core)',
               'cpu-skip-mpu':'lqemu_arm_mpu_storage(cpu, false) == 0',
               'graph-ignore-core-pin':'lq_tcg_arm_core_dispose(&core)==-EBUSY',
               'graph-ignore-clock-pin':'lq_tcg_arm_core_dispose(&core)==-EBUSY',
               'graph-keep-devices':'OBJECT(devices[i])->ref == 0',
               'graph-keep-container':'!core && qatomic_read(&observed_free[4])==1',
               'runtime-skip-join':'lq_tcg_runtime_shutdown(&result)==-EBUSY && !result.callbacks_joined',
               'runtime-skip-code':'!tcg_code_gen_epilogue && !tcg_init_ctx.code_gen_buffer',
               'runtime-skip-contexts':'!tcg_qemu_tb_exec && !tcg_ctx',
               'map-ignore-binding':'lq_tcg_arm_core_quiesce_devices(core,&runner)==-EBUSY',
               'map-early-completion':'!lq_tcg_arm_map_reclaimed(&map_retirement)',
               'map-no-receipt':': lq_tcg_arm_map_reclaimed(&map_retirement)',
               'restore-skip-regs':'actual==size && !memcmp(before,after,size)',
               'restore-skip-fpscr':'actual==size && !memcmp(before,after,size)',
               'restore-skip-mpu':'actual==size && !memcmp(before,after,size)',
               'restore-early-mutate':'actual==size && !memcmp(before,after,size)',
               'state-skip-irq':'actual==size && !memcmp(before,after,size)',
               'state-skip-timer':'actual==size && !memcmp(before,after,size)',
               'state-skip-dwt':'actual==size && !memcmp(before,after,size)',
               'state-allow-bound':'lq_tcg_arm_restore(&runner,disabled,disabled_size)==-EBUSY',
               'state-allow-fraction':'lq_tcg_arm_restore(&runner,blob,size)==expected',
               'state-early-cpu':'ARM_CPU(cpu)->env.regs[0]==reg',
               'state-allow-warp':'plan.controllers.timer_enabled==1 && plan.controllers.timer_expiry==1375',
               'state-ignore-hold':'lq_tcg_arm_core_quiesce_devices(core,&runner)==-EBUSY',
               'state-leave-irq':'!(cpu->interrupt_request&CPU_INTERRUPT_HARD)',
               'bound-wire-reserved':'lq_tcg_arm_snapshot_state(&runner,bad,size,&plan)==-EBADMSG',
               'bound-ignore-phase':'lq_tcg_arm_snapshot_state(&runner,bad,size,&plan)==-EBADMSG',
               'bound-ignore-dwt':'bound_dwt(cpu)==125',
               'bound-allow-native':'lq_tcg_arm_restore(&runner,blob,size)==-ENOTSUP',
               'core-skip-cpu':'io.cycles==6 && ARM_CPU(cpu)->env.regs[0]==42',
               'core-skip-timer':'core_route.event.at==core_queue.now+1000000',
               'core-skip-dwt':'s->dwt.count==123',
               'core-early-notify':'io.cycles==6 && ARM_CPU(cpu)->env.regs[0]==42',
               'core-early-cpu':'actual==size && !memcmp(before,after,size)',
               'core-ignore-frontier':'lq_tcg_arm_restore_core(&runner,core_state,core_state_size,&core_route,&invalid)==-EXDEV',
               'core-allow-service':'lq_tcg_arm_restore_core(&runner,blob,size,&core_route,host)==expected',
               'profile-clock':'clock_get_hz(lq_tcg_arm_core_clock(core))==expected_hz',
               'profile-irqs':'ARM_CPU(cpu)->env.nvic->num_irq==expected_irqs+16',
               'profile-priority':'ARM_CPU(cpu)->env.nvic->num_irq==expected_irqs+16',
               'profile-old':'lq_tcg_arm_core_config_image(chip_profile_legacy,sizeof(chip_profile_legacy),&out)==-EPROTONOSUPPORT',
               'profile-early-graph':'!first_cpu && !lq_tcg_arm_core_cpu(fresh)'}.get(args.control)
        retired='ARM core devices: registrations=4 retired=4 timer=cancelled clocks=3 irq=2 overlays=6 late=10000 cpu=retained' in output
        as_retired='ARM core AS: spaces=1 slotsFreed=1 storageFreed=1 heldReader=1 reclaimed=1 cpu=retained' in output
        fiber_exited=('ARM core owner: fiberReturned=1 rcuDetached=1 separateIo=1 ioJoined=1 cpu='+
                      ('released' if args.retire_cpu else 'retained')) in output
        cpu_freed='ARM core CPU: registered=0 vmstate=0 gdb=0 cacheFreed=1 cpuFreed=1 mpu=96 runtimeRestart=refused graph=retained' in output
        graph_freed='ARM core graph: containerFreed=1 clocksFreed=3 irqFreed=1 retainedView=refused externalPins=refused slot=cleared backing=caller' in output
        backing_freed='ARM core backing: regions=3 ramBlocksFreed=2 hostBuffersFreed=2 preallocatedPreserved=1' in output
        runtime_freed='ARM core runtime: rcuJoined=1 foreignReader=refused codeUnmapped=1 contextsReleased=1 repeated=1' in output
        mapping_freed='ARM core owned map: regions=3 metadataFreed=3 heldView=1 registryDetached=1 emptyRegistry=refused' in output
        cpu_restored='ARM core CPU restore suite: states=5 rejected=45 nativeLoads=0 resumed=1' in output
        state_restored='ARM core state restore suite: rejected=8 sameEpoch=1 pastEpoch=1 replayedIrq=1 timerFiredNs=2125 nativeLoads=0' in output
        bound_snapshot='ARM core bound snapshot: version=3 expiryPs=1375000 fractionalPlanPs=1437500 dwt=123,125,123 aggregate=refused nativeLoads=0' in output
        core_restored='ARM core bound restore suite: rejected=10 sameEpoch=1 fractionalReplay=1 afterReset=1 timerFiredPs=2062500 dwt=139 nativeLoads=0' in output
        profile_marker='ARM core chip profile: format=3 hz='+('8000000 irqs=128 priority=5' if args.chip_profile=='variant' else '16000000 irqs=96 priority=4')+' board=0'
        ok=(not timed_out and run.returncode==0 and bool(marker) and int(marker[1])>=77 and
            retired==retire and as_retired==retire_as and fiber_exited==args.owner_fiber and
            cpu_freed==args.retire_cpu and graph_freed==args.dispose_graph and backing_freed==args.dispose_graph and
            (profile_marker in output)==args.chip_config and core_restored==args.restore_core and bound_snapshot==args.snapshot_bound and state_restored==(args.restore_state and not args.restore_core) and cpu_restored==args.restore_cpu and mapping_freed==args.owned_mappings and runtime_freed==args.release_runtime and int(marker[2])==(16 if args.restore_core else 17 if args.restore_state else 15) and int(marker[3])==int(not args.retire_cpu)) if args.control=='normal' else not timed_out and run.returncode!=0 and bool(fault) and fault in output
        if transaction and args.control=='normal':
            receipt=re.search(r'ARM owned slices: count=(\d+) balanced=1 guest=(\d+)',output)
            ok=ok and 'ARM slice CPU work: processed=1 beforeExecute=1' in output and 'ARM slice entry: refused=7 zero=1 service=1 balanced=1' in output and 'ARM slice breakpoint: stopped=1 instructions=0' in output and output.count('ARM slice sleeping: zero=1 balanced=1')==2 and bool(receipt) and int(receipt[1])>=8 and int(receipt[2])==int(marker[2])
        instance_closed='ARM instance host: cpuFreed=1 mapPin=waited corePin=refused graphFreed=1 instanceFreed=1 buffersFreed=2' in output
        observed_checks=int(marker[1]) if marker else 0
        if args.instance and args.control=='normal':
            completed=re.search(r'ARM instance complete: checks=(\d+) guest=15 closed=1 buffers=2 runtime=1',output)
            if completed:observed_checks=int(completed[1])
            ok=(not timed_out and run.returncode==0 and bool(completed) and instance_closed and runtime_freed and fiber_exited and
                'ARM instance created: descriptorCopied=1 preflightDiscard=1 hz=16000000 irqs=96 priority=4 board=0' in output and
                'ARM instance exit: foreign=accepted zeroBudget=exit' in output and 'ARM instance exit: afterCpuFree=1000 rejected=1' in output and
                'ARM instance owner: closed=1 late=10000 guest=15 mmio=4 reset=1' in output)
            if args.rollback_empty:
                ok=ok and all('ARM empty rollback: stage='+str(stage)+' cpuCreated='+str(int(stage>=3))+' pin=refused reservedUntilFree=1 coreFreed=1 instanceFreed=1 nameReleased=1' in output for stage in (1,2,3,4))
        if args.failed_owner and args.control=='normal':
            completed=re.search(r'ARM failed owner complete: checks=(\d+) guest=0 closed=1 runtime=1',output)
            observed_checks=int(completed[1]) if completed else 0
            ok=(not timed_out and run.returncode==0 and bool(completed) and runtime_freed and fiber_exited and
                (stage!=5 or 'ARM failed owner: nativeNvicRefusal=1 cpuRealized=1 as=1 vcpu=1 published=0' in output) and
                ('ARM partial devices: stage='+str(stage)+' ') in output and
                'ARM failed owner: closed=1 asDetached=1 timersFreed=5 guest=0 late=10000' in output and
                'ARM failed owner: cpuFreed=1 graphFreed=1 instanceFreed=1 corePin=refused' in output)
        if args.empty_runtime and args.control=='normal':
            completed=re.search(r'ARM empty runtime complete: checks=(\d+) retries=([01]) io=1 foreign=refused joined=1 codeFreed=1 contextsFreed=1 repeat=1 newCore=refused guest=0',output)
            observed_checks=int(completed[1]) if completed else 0
            ok=not timed_out and run.returncode==0 and bool(completed) and int(completed[2])==int(empty_retry)
        if args.empty_reject_started and args.control=='normal':
            ok=ok and 'ARM empty runtime history: pendingCpu=refused startedOwner=refused graphs=0 cpu=0' in output
        if args.runtime_bridge and args.control=='normal':
            completed=re.search(r'ARM runtime bridge complete: checks=(\d+) guest=16 cpuFreed=1 graphFreed=1 instanceFreed=1 joined=1 codeFreed=1 buffers=2',output)
            observed_checks=int(completed[1]) if completed else 0
            ok=not timed_out and run.returncode==0 and bool(completed) and 'ARM runtime bridge: descriptorCopied=1 ownerCalls=1 foreignExit=1 reentry=refused guest=16 mmio=4 irq=1 reset=1 awake=1' in output
        if args.runtime_operations and args.control=='normal':
            completed=re.search(r'ARM runtime bridge complete: checks=(\d+) guest=26 cpuFreed=1 graphFreed=1 instanceFreed=1 joined=1 codeFreed=1 buffers=2',output)
            observed_checks=int(completed[1]) if completed else 0
            ok=not timed_out and run.returncode==0 and 'ARM instance operations complete: guest=26 registers=1 memory=1 break=1 watch=1 invalidate=1 nativeRestore=1 coreRestore=1 refusals=1' in output and bool(completed)
        if args.runtime_failures:
            completed=re.search(r'ARM runtime failure complete: checks=(\d+) stage=(\d+) handleCleared=1 graphs=0 cpu=0 joined=1 codeFreed=1 guest=0',output)
            observed_checks=int(completed[1]) if completed else 0
            ok=not timed_out and run.returncode==0 and bool(completed) and int(completed[2])==stage
        if args.public_engine and args.control=='normal':
            if args.public_failures:
                completed=re.search(r'ARM public failure complete: stage=(\d+) handleCleared=1 graphs=0 cpu=0 joined=1 guest=0',output)
                ok=not timed_out and run.returncode==0 and bool(completed) and int(completed[1])==stage
            else:
                completed=re.search(r'ARM public engine complete: checks=(\d+) api=2 guest=39 mmio=2 service=explicit systick=1 idleInstructions=0 handleFreed=1 graphFreed=1 joined=1 codeFreed=1',output)
                observed_checks=int(completed[1]) if completed else 0
                ok=not timed_out and run.returncode==0 and bool(completed)
                if args.public_frequency:ok=ok and ('ARM public frequency: legacy=refused preserved=1' if clock=='legacy' else 'ARM public frequency: rational=1 exactPhase=1 frequency=1 systick=1 refused=preserved owner=1') in output
        runs.append(dict(clock=clock,failedStage=stage,emptyRetries=empty_retry,instanceClosed=instance_closed,runTransaction=transaction,passed=ok,returncode=run.returncode,command=command,output=output,
                         timedOut=timed_out,checks=observed_checks,boundSnapshot=bound_snapshot,devicesRetired=retired,addressSpacesRetired=as_retired,
                         ownerFiberExited=fiber_exited,cpuFreed=cpu_freed,graphFreed=graph_freed,backingFreed=backing_freed,runtimeFreed=runtime_freed,mappingsFreed=mapping_freed,cpuRestored=cpu_restored,stateRestored=state_restored,coreRestored=core_restored,expectedFault=fault))
        print(clock,args.control,'passed' if ok else 'FAILED',output[-1800:],flush=True)
    if any(p.read_bytes()!=b for p,b in inputs.items()):raise ValueError('source changed during test')
    for p,data in inputs.items():
        target=dist/'source-snapshot'/p.name;target.parent.mkdir(exist_ok=True);target.write_bytes(data)
    if any(sha(base/p)!=h for p,h in before.items()) or any(sha(base/p)!=h for p,h in identity.items()):
        raise ValueError('accepted producer changed')
    result=dict(publicFrequency=args.public_frequency,publicHz=args.public_hz,publicRational=args.public_rational,publicEngine=args.public_engine,publicFailures=args.public_failures,runtimeOperations=args.runtime_operations,runtimeNoAssertions=args.runtime_no_assertions,passed=all(r['passed'] for r in runs),runtimeFailures=args.runtime_failures,runtimeBridge=args.runtime_bridge,emptyRuntime=args.empty_runtime,emptyMatrix=args.empty_matrix,emptyRejectStarted=args.empty_reject_started,failedOwner=args.failed_owner,failedMatrix=args.failed_matrix,rollbackEmpty=args.rollback_empty,instance=args.instance,runTransaction=args.run_transaction,comparePrepared=args.compare_prepared,control=args.control,retireDevices=retire,
                retireAddressSpaces=retire_as,ownerFiber=args.owner_fiber,retireCpu=args.retire_cpu,
                debugPointsSeeded=args.retire_cpu and not args.no_debug_seed,disposeGraph=args.dispose_graph,releaseRuntime=args.release_runtime,ownedMappings=args.owned_mappings,restoreCpu=args.restore_cpu,restoreState=args.restore_state,snapshotBound=args.snapshot_bound,restoreCore=args.restore_core,chipConfig=args.chip_config,chipProfile=args.chip_profile,runs=runs,commands=commands,
                linkCommand=link,sourceBindings={str(p):sha(p) for p in inputs},
                ownedPtimer=args.owned_ptimer,profileReaderPrefix='lq_tcg_profile_chip_',originalCoreSourceSha256=sha(own/'arm_core.c'),executableSha256=sha(exe),
                baseIdentity=identity,acceptanceSha256=sha(args.acceptance),inventorySha256=sha(args.inventory),
                nativeSources=native_sources,removedMain=main_obj[0],replacedPhysmem=old_physmem,
                replacedTbMaint=old_tb,replacedArmTlb=old_tlb,replacedClock=old_clock,replacedNvic=old_nvic,replacedPtimer=old_ptimer,linkMapSha256=sha(link_map),
                baseObjectsSha256=hashlib.sha256(json.dumps(before,sort_keys=True).encode()).hexdigest(),
                scope='Bootstrap a private ARMv7M core and address space without instantiating legacy STM32. '
                      'Real Thumb/MMIO timestamps/IRQ/WFI/power reset, invalid configuration preflight and fresh discard. '
                      'Optional core-device producer quiescence with pending timer, clock/IRQ/MMIO and registration removal. '
                      'Optional private CPU AS retirement and receipt after native AS/storage callbacks; held RCU reader and observed native frees. '
                      'Optional stopped-owner CPU registration/TLB/cache/object release with RCU receipt. '
                      'Optional reference-guarded graph disposal with retained real FlatView and heap-free observation. '
                      'Caller-owned preallocated RAM wrappers/blocks/buffers are also retired after a held RCU reader. '
                      'Optional terminal RCU/TCG code/context shutdown after coordinated native I/O-owner detach. '
                      'Optional owned map integration on the private CPU AS through execution and registered-empty-map retirement. '
                      'Optional CPU-only restore application with native serialization and no native load calls; controllers/clock/aggregate load remain separate. '
                      'Optional native-timer aggregate CPU/NVIC/SysTick/DWT/own-clock restore with integral-ns origin shifts and explicit service/IRQ/Core-binding refusals. '
                      'Other global roots and partially failed realization remain outside complete destroy/rollback, '
                      'public CPU table, Core integration, descriptor MCU, licensing exclusion or speed acceptance.')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    return 0 if result['passed'] else 1


if __name__=='__main__':raise SystemExit(main())
