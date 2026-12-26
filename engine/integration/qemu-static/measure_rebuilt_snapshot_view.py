"""Bind the paired-cost harness to the completely rebuilt Native candidate.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import subprocess
import sys
from native_packet_sdk import sha,save
from test_context_retirement import verify


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('native','parent-native','functional','diagnostic','client','reference','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();native=json.loads(args.native.read_text());verify(native)
    assert native['sourceUnits']==722 and not native['nativeObjectReuse']
    output=args.output.resolve();binding=output.with_name(output.name+'-inputs.json');assert not binding.exists()
    inputs={str(file.resolve()):sha(file) for file in (args.native,args.parent_native,Path(__file__))}
    save(binding,dict(passed=True,providers=dict(fast=native['provider']),nativeReport=str(args.parent_native.resolve()),
        inputs=inputs,artifacts={native['provider']:native['providerSha256']},sourceUnits=722,nativeObjectReuse=False,
        candidateNativeReport=str(args.native.resolve()),candidateNativeReportSha256=sha(args.native)))
    command=[sys.executable,'-B',str(Path(__file__).with_name('measure_irq_workspace.py')),'--build',str(binding),
        '--functional-fast',str(args.functional.resolve()),'--functional-diagnostic',str(args.diagnostic.resolve()),
        '--client',str(args.client.resolve()),'--reference',str(args.reference.resolve()),'--output',str(output)]
    subprocess.run(command,check=True)


if __name__=='__main__':main()
