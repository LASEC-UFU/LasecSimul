"""Require service exclusion and actual rejection against an active baseline.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import subprocess
from stage_mcu_profile import sha


def verify(args,inventory,identity):
    if not args.vm_services_reference_dir or not args.vm_services_reference_acceptance:raise ValueError('VM service baseline missing')
    baseline=json.loads(args.vm_services_reference_acceptance.read_text())
    if not baseline['passed']:raise ValueError('VM service baseline unaccepted')
    for name,key in [('qemu-system-arm.exe','exeSha256'),('lqemu-arm.dll','dllSha256')]:
        if sha((args.vm_services_reference_dir/name).read_bytes())!=baseline[key]:raise ValueError('VM service baseline changed')
    for name in ('system/balloon.c','backends/cryptodev.c','backends/cryptodev-builtin.c','stats/stats-qmp-cmds.c'):
        if name in inventory['sources']:raise ValueError('VM service source remains linked: '+name)
    for name in ('include/sysemu/balloon.h','include/sysemu/stats.h','include/sysemu/cryptodev.h','include/hw/virtio/virtio.h',
                 'include/hw/virtio/virtio-crypto.h','include/standard-headers/linux/virtio_crypto.h','include/standard-headers/linux/virtio_ring.h'):
        if name in inventory['includes']:raise ValueError('VM service header remains compiled: '+name)
    own=inventory['sources']['system/lqemu-no-vm-services.c']
    if own['spdx']!=['GPL-3.0-or-later'] or own['historical_contributions_clause'] or len(own['objects'])!=1:
        raise ValueError('unexpected VM service frontier provenance')
    def symbols(path):
        result=subprocess.run(['nm','--defined-only',str(path)],capture_output=True,text=True,check=True)
        return {line.split()[-1] for line in result.stdout.splitlines() if line.split()}
    removed={'add_stats_callbacks','add_stats_entry','add_stats_schema','apply_str_list_filter','qemu_add_balloon_handler',
             'qemu_remove_balloon_handler','cryptodev_backend_cleanup','cryptodev_backend_close_session',
             'cryptodev_backend_create_session','cryptodev_backend_crypto_operation','cryptodev_backend_free_client',
             'cryptodev_backend_is_ready','cryptodev_backend_is_used','cryptodev_backend_new_client',
             'cryptodev_backend_set_ready','cryptodev_backend_set_used'}
    if not removed<=symbols(args.vm_services_reference_dir/'lqemu-arm.dll'):raise ValueError('VM baseline symbols missing')
    frontier={'qmp_balloon','qmp_query_balloon','qmp_query_cryptodev','qmp_query_stats','qmp_query_stats_schemas'}
    for path in (args.dll,args.exe):
        found=symbols(path)
        if found&removed or not frontier<=found:raise ValueError('VM service symbol projection failed')
    report=json.loads(args.vm_services_contracts.read_text())
    if not report['passed'] or report['fixtureSha256']!=sha(Path(__file__).with_name('test_vm_services.py').read_bytes()):
        raise ValueError('VM service fixture failed or changed')
    if len(report['runs'])!=2 or {r['producer'] for r in report['runs']}!={'reference','candidate'}:raise ValueError('VM producer coverage')
    expected={'query-balloon':2,'balloon':6,'query-cryptodev':2,'query-stats':10,'query-stats-schemas':6}
    for run in report['runs']:
        producer=baseline if run['producer']=='reference' else identity
        if any(run[k]!=producer[k] for k in ('exeSha256','dllSha256')):raise ValueError('VM service test identity differs')
        if len(run['requests'])!=31 or len(run['replies'])!=31:raise ValueError('VM service QMP coverage incomplete')
        counts={name:0 for name in expected}
        for request,reply in zip(run['requests'],run['replies']):
            if request['id']!=reply.get('id'):raise ValueError('VM service QMP response mismatch')
            name=request['execute'];arg=request.get('arguments')
            if name not in expected:continue
            counts[name]+=1
            if run['producer']=='candidate':
                if 'VM balloon/cryptodev/stats services are unavailable' not in reply.get('error',{}).get('desc',''):
                    raise ValueError('VM service not explicitly rejected')
            elif name in ('balloon','query-balloon'):
                if reply.get('error',{}).get('class')!='DeviceNotActive':raise ValueError('old balloon unexpectedly active')
            elif name=='query-cryptodev':
                if len(reply.get('return',[]))!=1 or reply['return'][0]['id']!='probe':raise ValueError('old crypto object missing')
            elif name=='query-stats-schemas' and arg=={'provider':'cryptodev'}:
                if not reply.get('return'):raise ValueError('old crypto schema missing')
            elif name=='query-stats' and arg=={'target':'cryptodev'}:
                stats=reply.get('return',[])
                if len(stats)!=1 or stats[0].get('qom-path')!='/objects/probe' or len(stats[0]['stats'])!=4:
                    raise ValueError('old crypto counters missing')
            elif 'error' in reply:raise ValueError('invalid old VM service command')
        if counts!=expected or run['nodesBefore']!=run['nodesAfter']:raise ValueError('VM service coverage/state mismatch')
        if run['producer']=='candidate' and (run['cryptoStartup']['returncode']==0 or
             'invalid object type: cryptodev-backend-builtin' not in run['cryptoStartup']['stderr']):raise ValueError('crypto object startup admitted')
    return {'vmDeviceServicesExcluded':True,'vmServiceRejections':26,'vmPrivateSymbolsExcluded':16,
            'vmServicesContractsSha256':sha(args.vm_services_contracts.read_bytes()),'vmBaselineCryptoObjectVerified':True,
            'vmBaselineCryptoSchemaAndCountersVerified':True}
