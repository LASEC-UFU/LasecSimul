"""Compare the 1.71x observation with immutable runtime and host-counter evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import defaultdict
import hashlib
import json
from pathlib import Path
import re
from statistics import median

sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('original-index', 'observe-index', 'affinity-index', 'frequency-index', 'power-snapshot', 'source-snapshots', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    def load(index, owned_only=False):
        out = []
        for row in json.loads(index.read_text())['runs']:
            if owned_only and row['case'] != 'owned':continue
            path = Path(row['report'])
            if row.get('returncode', 0) or sha(path) != row['sha256']:raise ValueError('observation failed/changed: ' + str(path))
            report = json.loads(path.read_text())
            if not report['passed'] or report['requestedFactors'] != [0]:raise ValueError('invalid runtime report')
            out.append((path, report))
        return out
    original = load(args.original_index, True)
    observed, affinity, frequency = (load(p) for p in (args.observe_index, args.affinity_index, args.frequency_index))
    identity = original[0][1]['hashes']
    if not all(report['hashes'] == identity for _, report in original + observed + affinity + frequency):
        raise ValueError('the simulator, firmware or adapter changed between observations')
    if not all(r['environment'] == original[0][1]['environment'] and
               r['fixtureSha256'] == original[0][1]['fixtureSha256'] for _, r in original):
        raise ValueError('original outlier had a different configuration')
    snapshots = json.loads(args.source_snapshots.read_text())['entries']
    for entry in snapshots:
        if sha(Path(entry['snapshot'])) != entry['sha256']:raise ValueError('frozen tool source changed')
    tool_hashes = {entry['sha256'] for entry in snapshots}
    for _, report in original + observed + affinity + frequency:
        if report['fixtureSha256'] not in tool_hashes:raise ValueError('original fixture bytes not preserved')
        if 'hostObserver' in report and report['hostObserver']['sourceSha256'] not in tool_hashes:
            raise ValueError('original host-monitor bytes not preserved')
    def temporal(report):
        s = report['runs'][0]['samples']
        return [(s[min(i+10,len(s)-1)]['mcuVirtualNs']-s[i]['mcuVirtualNs'])/1e6 /
                (s[min(i+10,len(s)-1)]['wallMs']-s[i]['wallMs']) for i in range(0,len(s)-1,10)]
    def image(report):
        values = re.findall(r'\[LQEMU_HOST\] carregou (\w+)', report['coreLog'])
        if len(values) != 1:raise ValueError('one loaded image required')
        return values[0]
    originals = []
    for path, report in original:
        fields = re.findall(r'\[LQEMU_OWNED\] detached ([^\n]+)', report['coreLog'])
        if len(fields) != 1:raise ValueError('missing owned execution counters')
        counts = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', fields[0])}
        irq = list(map(int, re.findall(r'\[V\] (\d+)', report['firmwareText'])))
        originals.append(dict(report=str(path), sha256=sha(path), rate=report['runs'][0]['mcuRate'],
            approximatelyOneSecondRates=temporal(report), dllBase=image(report),
            perSysTick={key: counts[key]/counts['events'] for key in ('slices','instructions','native','idle')},
            irqResultMedian=median(irq), totalGuestInstructions=counts['instructions']))
    for key in ('slices','instructions','native','idle'):
        values = [r['perSysTick'][key] for r in originals]
        if max(values)/min(values)-1 > .001:raise ValueError('work per virtual time differs materially')
    if len({r['irqResultMedian'] for r in originals}) != 1:raise ValueError('guest IRQ timing differs')
    fastest = max(originals, key=lambda r:r['rate'])
    blocks = fastest['approximatelyOneSecondRates']
    sustained = any(all(v >= fastest['rate']*.95 for v in blocks[i:i+3]) for i in range(len(blocks)-2))
    if not sustained:raise ValueError('high rate was not sustained over three consecutive blocks')
    def host_rows(reports):
        rows = []
        for path, report in reports:
            run = report['runs'][0];a,b = run['samples'][0],run['samples'][-1]
            ha,hb = a['host'],b['host'];wall = (b['wallMs']-a['wallMs'])/1000
            cpu = (sum(hb['thread'].values())-sum(ha['thread'].values()))/1e7
            config = report['hostObserver'];pin = config['pinnedCpu']
            if pin is not None and report['hostObserverCleanup'] != dict(stopped=True,affinityRestored=True):
                raise ValueError('test affinity not restored')
            per_cpu = []
            for start,end in zip(ha['processors'],hb['processors']):
                total = end['kernel100ns']+end['user100ns']-start['kernel100ns']-start['user100ns']
                per_cpu.append((total-end['idle100ns']+start['idle100ns'])/total)
            powers = [s['host'].get('powerCounters') for s in run['samples']]
            perf = [x['performance'].get(f'0,{pin}') for x in powers if x and pin is not None]
            perf = [x for x in perf if x is not None]
            rows.append(dict(report=str(path), sha256=sha(path), pinnedCpu=pin,
                rate=run['mcuRate'], ownerCpuSeconds=cpu, ownerCpuFraction=cpu/wall,
                virtualSecondsPerOwnerCpuSecond=(b['mcuVirtualNs']-a['mcuVirtualNs'])/1e9/cpu,
                approximatelyOneSecondRates=temporal(report), processorBusyFractions=per_cpu,
                pageFaultDelta=hb['pageFaults']-ha['pageFaults'], dllBase=image(report),
                medianQueryMs=median(s['host']['queryMs'] for s in run['samples']),
                pinnedProcessorPerformancePercent=median(perf) if perf else None))
        return rows
    obs, pins, freqs = map(host_rows, (observed, affinity, frequency))
    same_base = defaultdict(list)
    for row in obs:same_base[row['dllBase']].append(row['rate'])
    base_counterexample = any(max(v)/min(v)>1.15 for v in same_base.values())
    if not base_counterexample:raise ValueError('same-base host observations do not disprove a base-only explanation')
    def group(rows):
        grouped = defaultdict(list)
        for row in rows:grouped[str(row['pinnedCpu'])].append(row['rate'])
        return {k: dict(rates=v, median=median(v)) for k,v in grouped.items()}
    pin_groups, frequency_groups = group(pins),group(freqs)
    power = json.loads(args.power_snapshot.read_text(encoding='utf-8-sig'))
    parking = [p for p in power if p['Counter']=='parking status' and re.fullmatch(r'0,\d+',p['Instance'])]
    result = dict(analysisIntegrityVerified=True, originalOutlierRootCauseProven=False,
        sameSimulatorAndFirmware=True, sameOriginalConfiguration=True,
        originalOutlierSustained=sustained, virtualWorkPreservedWithinRelativeTolerance=.001,
        originals=originals, observations=obs, affinity=pins, frequency=freqs,
        affinityGroups=pin_groups, frequencyGroups=frequency_groups,
        cpu19VsUnpinnedPercent=(pin_groups['19']['median']/pin_groups['None']['median']-1)*100,
        parkedProcessorsInSnapshot=sum(p['Value']==1 for p in parking), logicalProcessorsInSnapshot=len(parking),
        sameBaseFastSlowCounterexample=base_counterexample, dllBaseAloneExplainsVariation=False, performanceRegressionResolved=False,
        identities=identity,
        inputs={str(p):sha(p) for p in (args.original_index,args.observe_index,args.affinity_index,args.frequency_index,args.power_snapshot,args.source_snapshots)},
        analyzerSha256=sha(Path(__file__)),
        scope='The 1.71x run used identical code/configuration and sustained its speed. '
              'Read-only host counters and reversible owner-only affinity reproduce a large host-placement effect. '
              'High and low rates also occurred at the same DLL base. The original run did not record CPU placement, '
              'frequency or host counters, so its exact historical cause is not proven. '
              'PDH performance/parking are OS-reported indicators; thread cycle counts are not converted to GHz. '
              'No system power-plan changes, automatic product affinity policy or regression acceptance.')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    print('Integrity verified; CPU19 vs unpinned:',result['cpu19VsUnpinnedPercent'],'%; parked:',result['parkedProcessorsInSnapshot'])


if __name__ == '__main__':main()
