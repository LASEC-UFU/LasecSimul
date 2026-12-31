"""Bind the full v10 rebuild to product payloads and replay its checkpoint suite.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
from native_direct_checkpoint_update import NAMES,PROFILE_SHA256
from provider_resource_info import inspect
from test_context_retirement import verify
from test_service_api import ROOT,sha,save


def read(path):return json.loads(Path(path).read_text(encoding='utf-8'))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','base','descriptor'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();root=args.experiment.resolve();own=Path(__file__).parent
    full=root/'native rebuilt v10 with spaces/report.json';native=read(full);verify(native)
    assert native['passed'] and native['sourceUnits']==722 and not native['nativeObjectReuse']
    execution=read(root/'native rebuilt v10 with spaces-bundle-execution.json')
    assert execution['passed'] and execution['reportSha256']==sha(full) and execution['ownedSourceUpdates']==47
    profile=root/'direct-checkpoint-v10-bundle-v2/update/owned-update.json'
    assert sha(profile)==PROFILE_SHA256
    product={}
    for name in NAMES:
        relative=Path(name).relative_to('fs');file=full.parent/'source'/relative
        current=ROOT/relative.relative_to('project')
        assert sha(file)==sha(current),(file,current)
        product[str(current)]=sha(current)
    binary=Path(native['provider']).read_bytes()
    assert b'Direct checkpoint plan differs from serialized reference' not in binary
    assert b'directCheckpointSynthetic=' not in binary
    tool=Path(native['sdkRoot'])/'bin/objdump.exe'
    text=subprocess.run([str(tool),'-p',native['provider']],stdout=subprocess.PIPE,stderr=subprocess.PIPE,check=True).stdout.decode()
    section=text.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
    metadata=dict(exports=[list(row) for row in re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M)],
        imports=sorted(set(re.findall(r'DLL Name:\s*(\S+)',text))),resource={key:value for key,value in inspect(native['provider']).items() if key!='path'})
    reference=read(root/'bitmap-native-v1/report.json')['metadata']['reference']
    assert metadata==reference and len(metadata['exports'])==205
    clients=root/'clients-integrated-v1'
    subprocess.run([sys.executable,'-B',str(own/'build_current_checkpoint_clients.py'),
        '--core',str(root/'main-integrated-v1/report.json'),'--reuse',str(root/'clients-v5/report.json'),'--output',str(clients)],check=True)
    wrapper=root/'rebuilt-provider-v1';(wrapper/'fast').mkdir(parents=True,exist_ok=False)
    save(wrapper/'fast/report.json',native)
    save(wrapper/'report.json',dict(passed=True,providers=dict(fast=native['provider']),nativeReport=str(full),nativeReportSha256=sha(full)))
    campaign=root/'campaign-rebuilt-v1'
    subprocess.run([sys.executable,'-B',str(own/'test_direct_checkpoint.py'),
        '--clients',str(clients/'report.json'),'--native',str(root/'native-v3/report.json'),
        '--base',str(args.base.resolve()),'--descriptor',str(args.descriptor.resolve()),'--output',str(campaign),
        '--fast-native',str(wrapper/'report.json'),'--selective-mutant',str(root/'bitmap-native-v1/report.json'),'--functional-only'],check=True)
    report=read(campaign/'report.json');assert report['passed'] and report['functionalProcesses']==285 and report['timedWindows']==0
    for file,digest in product.items():assert sha(file)==digest
    verify(native)
    save(root/'rebuilt-acceptance-v1.json',dict(passed=True,inputs={str(file):sha(file) for file in (full,profile,args.base.resolve(),args.descriptor.resolve(),Path(__file__).resolve(),tool)},
        product=product,fullRebuiltUnits=722,nativeObjectReuse=False,checkpointPayloadsMatchProduct=12,
        originalExportsPreserved=205,metadata=metadata,diagnosticsExcludedFromFastBinary=True,
        functionalProcesses=285,functionalReportSha256=sha(campaign/'report.json'),
        mainReportSha256=sha(root/'main-integrated-v1/report.json'),clientsReportSha256=sha(clients/'report.json'),
        irqThroughputMeasured=False,largeGrantsEnabled=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,fullRebuiltUnits=722,functionalProcesses=285,originalExportsPreserved=205)))


if __name__=='__main__':main()
