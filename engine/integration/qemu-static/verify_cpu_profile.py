"""Check the MCU frontend projection against accepted inputs and real execution.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import re
import subprocess
from stage_mcu_profile import ROOT, sha


def verify(args, inventory, identity):
    if not args.cpu_reference_dir or not args.cpu_reference_acceptance:
        raise ValueError("CPU projection requires an accepted reference")
    baseline = args.cpu_reference_dir
    accepted = json.loads(args.cpu_reference_acceptance.read_text())
    if not accepted["passed"]: raise ValueError("unaccepted CPU baseline")
    for name, key in (("qemu-system-arm.exe", "exeSha256"), ("lqemu-arm.dll", "dllSha256")):
        if sha((baseline/name).read_bytes()) != accepted[key]: raise ValueError("CPU baseline binary changed")
    old_inventory_bytes = (baseline/'inventory.json').read_bytes()
    if sha(old_inventory_bytes) != accepted["inventorySha256"]: raise ValueError("CPU baseline inventory changed")
    old_inventory = json.loads(old_inventory_bytes)
    old_header = (baseline/'target/arm/helper.h').read_bytes()
    if sha(old_header) != old_inventory['includes']['target/arm/helper.h']['sha256']:
        raise ValueError("baseline helper declarations not measured")
    for name in ("target/arm/tcg/neon_helper.c", "target/arm/tcg/translate-neon.c"):
        if name not in old_inventory['sources'] or name in inventory['sources']:
            raise ValueError("NEON source exclusion not proven")
    def declarations(text): return set(re.findall(r'DEF_HELPER[^\n(]*\((\w+)', text))
    current_header = (args.source/'target/arm/helper.h').read_text()
    removed = declarations(old_header.decode()) - declarations(current_header)
    if len(removed) != 158: raise ValueError("unexpected removed NEON runtime declarations")
    for suffix in ('dp', 'ls', 'shared'):
        if f'@build/target/arm/tcg/decode-neon-{suffix}.c.inc' in inventory['includes']:
            raise ValueError("NEON decoder still included")
    if any('decode-neon-' in name for name in inventory['includes']): raise ValueError("NEON decoder still compiled")
    def symbols(path):
        output = subprocess.run(['nm','--defined-only',str(path)],capture_output=True,text=True,check=True).stdout
        return {line.split()[-1] for line in output.splitlines() if line.split()}
    omitted = {'helper_'+name for name in removed} | {'disas_neon_dp','disas_neon_ls','disas_neon_shared'}
    if not omitted <= symbols(baseline/'lqemu-arm.dll'): raise ValueError("baseline NEON symbols missing")
    for path in (args.dll, args.exe):
        found = symbols(path)
        if found & omitted: raise ValueError("NEON runtime still linked")
        if not {'gen_gvec_sri','gen_gvec_sli','gen_srshr32_i32','gen_urshr32_i32','helper_vfp_adds'} <= found:
            raise ValueError("shared/scalar translation removed")
    report = json.loads(args.cpu_profile.read_text())
    if not report['passed'] or report['producers']['candidate'] != {key:identity[key] for key in ('exeSha256','dllSha256')}:
        raise ValueError("CPU tests belong to another producer")
    if report['producers']['reference'] != {key:accepted[key] for key in ('exeSha256','dllSha256')}:
        raise ValueError("CPU tests baseline differs")
    files = {'fixtureSha256':Path(__file__).with_name('test_cpu_profile.py'),
             'firmwareSourceSha256': ROOT/'engine/benchmarks/firmware/stm32/cpu_profile.c',
             'firmwareSha256': ROOT/'engine/benchmarks/firmware/stm32/build/cpu-profile.elf',
             'fpFirmwareSha256': ROOT/'engine/benchmarks/firmware/stm32/build/fp.elf'}
    if any(sha(path.read_bytes()) != report[key] for key,path in files.items()): raise ValueError("CPU fixture/firmware changed")
    expected_cpus = {'cortex-a9','cortex-a9,neon=off,vfp-d32=off','arm926'}
    for label in ('reference','candidate'):
        runs = [run for run in report['cpuRuns'] if run['producer'] == label]
        if len(runs) != 3 or {run['cpu'] for run in runs} != expected_cpus: raise ValueError("CPU startup coverage incomplete")
        for run in runs:
            if label == 'reference':
                if run['returncode'] or not any(row.get('id') == 1 and len(row.get('return',[])) == 1 for row in run['replies']):
                    raise ValueError("baseline CPU did not realize")
            elif run['returncode'] == 0 or 'Only Cortex-M CPUs without NEON are available' not in run['stderr']:
                raise ValueError("incompatible CPU startup not rejected")
    runs = report['firmwareRuns']
    expected = {(label,firmware,round) for label in ('reference','candidate') for firmware in ('cpu-profile','fp') for round in range(3)}
    if len(runs) != 12 or {(r['producer'],r['firmware'],r['round']) for r in runs} != expected:
        raise ValueError("CPU firmware comparison incomplete")
    references = {}
    for run in runs:
        result = run['result']; lines = result.get('lines',[])
        if not result.get('fiberConfirmed') or result.get('startupNs') != 0 or len(lines) != 3:
            raise ValueError("CPU firmware not executed in deterministic library mode")
        if (result.get('coreSha256') != identity['coreSha256'] or
            result.get('cpuUsageMeasured') is not False or result.get('core') is not None or
            result.get('qemu') is not None or result.get('uartMonitor', {}).get('dropped') != 0 or
            not result.get('uartMonitor', {}).get('samples')):
            raise ValueError("CPU functional capture measured blocking CPU usage or lacks loss-free UART evidence")
        if run['firmware'] == 'cpu-profile' and lines != ['[V] errors=0 faults=3 fault_errors=0 fpu=3 dsp=2 status=00010000,00010000,00080000']*3:
            raise ValueError("FPU/DSP/undefined instruction regression")
        references.setdefault(run['firmware'],lines)
        if lines != references[run['firmware']]: raise ValueError("CPU firmware behavior differs")
    return {'neonRuntimeExcluded':True,'neonHelpersExcluded':158,'neonDecoderSymbolsExcluded':3,
            'cpuProfileContractsSha256':sha(args.cpu_profile.read_bytes()),'cpuFirmwareComparisons':12,
            'incompatibleCpuStartupRejections':3,'cpuReferenceDllSha256':accepted['dllSha256']}
