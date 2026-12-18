"""Verify excluded host platform code and QMP rejection against both producers.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import subprocess
from stage_mcu_profile import sha


def verify(args,inventory,identity):
    if not args.platform_reference_dir or not args.platform_reference_acceptance:raise ValueError('platform baseline missing')
    accepted=json.loads(args.platform_reference_acceptance.read_text())
    if not accepted['passed']:raise ValueError('platform baseline not accepted')
    for name,key in [('qemu-system-arm.exe','exeSha256'),('lqemu-arm.dll','dllSha256')]:
        if sha((args.platform_reference_dir/name).read_bytes())!=accepted[key]:raise ValueError('platform baseline changed')
    for name in ('hw/cxl/cxl-host-stubs.c','hw/mem/cxl_type3_stubs.c','ebpf/ebpf_rss-stub.c','hw/smbios/smbios-stub.c'):
        if name in inventory['sources']:raise ValueError('excluded platform source linked: '+name)
    forbidden=('ebpf/ebpf_rss.h','include/hw/firmware/smbios.h','include/hw/virtio/virtio-net.h','include/hw/i386/pc.h')
    if any(name in inventory['includes'] for name in forbidden) or any(name.startswith('include/hw/cxl/') for name in inventory['includes']):
        raise ValueError('excluded platform header remains compiled')
    own=inventory['sources']['hw/mem/lqemu-no-cxl.c']
    if own['spdx']!=['GPL-3.0-or-later'] or own['historical_contributions_clause'] or len(own['objects'])!=1:
        raise ValueError('unexpected CXL frontier provenance')
    report=json.loads(args.platform_contracts.read_text())
    if not report['passed'] or report['fixtureSha256']!=sha(Path(__file__).with_name('test_mcu_platform.py').read_bytes()):
        raise ValueError('platform fixture changed or failed')
    if len(report['runs'])!=2 or {r['producer'] for r in report['runs']}!={'reference','candidate'}:
        raise ValueError('platform producer coverage incomplete')
    expected={'cxl-inject-general-media-event','cxl-inject-dram-event','cxl-inject-memory-module-event','cxl-inject-poison',
              'cxl-inject-uncorrectable-errors','cxl-inject-correctable-error','cxl-add-dynamic-capacity','cxl-release-dynamic-capacity'}
    quiet={'cxl-inject-general-media-event','cxl-inject-dram-event','cxl-inject-memory-module-event'}
    for run in report['runs']:
        producer=identity if run['producer']=='candidate' else accepted
        if any(run[k]!=producer[k] for k in ('exeSha256','dllSha256')):raise ValueError('platform test identity differs')
        pairs=[(request,reply) for request,reply in zip(run['requests'],run['replies']) if request['execute'].startswith('cxl-')]
        if len(pairs)!=16 or {p[0]['execute'] for p in pairs}!=expected:raise ValueError('platform QMP coverage incomplete')
        for request,reply in pairs:
            if reply.get('id')!=request['id']:raise ValueError('platform QMP response mismatch')
            if run['producer']=='candidate':
                if 'CXL is unavailable in the LQEMU MCU library profile' not in reply.get('error',{}).get('desc',''):
                    raise ValueError('CXL did not reject')
            elif request['execute'] in quiet:
                if reply.get('return')!={}:raise ValueError('baseline no-op missing')
            elif 'CXL Type 3 support is not compiled in' not in reply.get('error',{}).get('desc',''):
                raise ValueError('baseline CXL error missing')
        if run['nodesBefore']!=run['nodesAfter']:raise ValueError('platform operation changed block nodes')
        status=[reply for request,reply in zip(run['requests'],run['replies']) if request['execute']=='query-status']
        if len(status)!=1 or status[0].get('return',{}).get('status')!='paused':raise ValueError('MCU control not retained')
        if run['producer']=='candidate' and (run['smbios']['returncode']==0 or 'SMBIOS is unavailable' not in run['smbios']['stderr']):
            raise ValueError('SMBIOS not explicitly rejected')
    def symbols(path):
        result=subprocess.run(['nm','--defined-only',str(path)],capture_output=True,text=True,check=True)
        return {line.split()[-1] for line in result.stdout.splitlines() if line.split()}
    excluded={'ebpf_rss_init','ebpf_rss_is_loaded','ebpf_rss_load','ebpf_rss_load_fds','ebpf_rss_set_all','ebpf_rss_unload',
              'cxl_machine_init','cxl_fmws_link_targets','cxl_hook_up_pxb_registers','cfmws_ops','smbios_entry_add'}
    if not excluded<=symbols(args.platform_reference_dir/'lqemu-arm.dll'):raise ValueError('platform baseline symbols missing')
    for path in (args.dll,args.exe):
        found=symbols(path)
        if found&excluded or not {'qmp_cxl_inject_poison','qmp_cont','qmp_stop'}<=found:raise ValueError('platform symbol exclusion/control failed')
    return {'cxlEbpfSmbiosExcluded':True,'cxlRejections':16,'oldCxlNoOpSuccesses':6,
            'platformContractsSha256':sha(args.platform_contracts.read_bytes()),'platformReferenceDllSha256':accepted['dllSha256']}
