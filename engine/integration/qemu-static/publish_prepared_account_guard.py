# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify and publish a non-promoted prepared-account experiment, without binaries."""
import argparse
import json
from pathlib import Path
import statistics
from zipfile import ZipFile, ZIP_DEFLATED
from test_service_api import ROOT, sha, save
from test_context_retirement import verify
from compare_irq_mmio_trace import parse_trace, compare, fixture_oracle


def main():
    if not __debug__:
        raise SystemExit('Run without Python -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('report','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();path=args.report.resolve();directory=path.parent
    report=json.loads(path.read_text());assert report['passed'] and not report['promoted'] and not report['grantsChanged']
    assert not report['fullAuditComplete'] and report['compilerJobs']==1
    for group in ('inputs','protected','artifacts'):
        for file,digest in report[group].items():
            assert sha(file)==digest,file
    native=json.loads(Path(report['nativeReport']).read_text());verify(native)
    assert sha(report['nativeReport'])==report['nativeReportSha256']
    assert native['recompiledUnits']==1 and native['reusedObjects']==721 and not native['fullNativeRebuild']
    reference=next(row['command'][1] for row in report['commands'] if row['name']=='perf-0-exclusive-reference')
    assert native['providerSha256']!=sha(reference)
    assert (directory/'source/before-prepared_run.c').read_bytes()==(ROOT/'engine/cpu/tcg/prepared_run.c').read_bytes()
    assert report['mmioEqual'] and report['ramEqual']
    assert set(report['traceControls'])=={'timestamp','address','width','value','missing','duplicate','order'}
    assert len(report['performance'])==56
    for backend in ('exclusive','service'):
        ratios=[]
        for pair in range(14):
            values={row['variant']:row for row in report['performance'] if row['backendName']==backend and row['pair']==pair}
            assert set(values)=={'reference','candidate'}
            for row in values.values():
                assert row['passed'] and row['interrupts']==10000 and row['affinityRestored'] and row['shutdownCompleted']
                assert not row['profileEnabled'] and not row['stateSnapshot']
            ratios.append(values['candidate']['achievedFactor']/values['reference']['achievedFactor'])
        assert ratios==report['statistics'][backend]['pairedRatios']
        assert statistics.median(ratios)==report['statistics'][backend]['medianPairedRatio']
        assert sum(ratio>1 for ratio in ratios)==report['statistics'][backend]['fasterPairs']
    traces=[];states=[]
    for variant in ('reference','candidate'):
        for backend in ('exclusive','service'):
            trace=parse_trace((directory/f'trace-{variant}-{backend}.log').read_text(encoding='utf-8'))
            fixture_oracle(trace);traces.append(trace)
            states.append(json.loads((directory/f'{variant}-{backend}-state.json').read_text()))
    for trace in traces:
        compare(traces[0],trace)
    assert all(state==states[0] for state in states)
    payload={}

    def add(name,file):
        data=Path(file).read_bytes();data.decode('utf-8')
        assert b'\0' not in data and name not in payload,name
        payload[name]=data

    add('reports/experiment.json',path);add('reports/native.json',report['nativeReport'])
    for file in ('commands.json','performance.json','closure.json','build-recipe.json'):
        add('reports/'+file,directory/file)
    for row in report['commands']:
        file=directory/row['log'];assert sha(file)==row['logSha256'] and row['returncode']==row['expected']
        if row['name'].startswith('negative-'):
            assert 'before==warmup/(1000000000/hz)-1' in file.read_text(encoding='utf-8')
        if row['name'] not in ('dependencies','compile','link'):
            add('logs/'+file.name,file)
    for variant in ('reference','candidate'):
        for backend in ('exclusive','service'):
            file=directory/f'{variant}-{backend}-state.json';add('states/'+file.name,file)
    for file in (directory/'source').iterdir():
        if file.is_file():
            add('source-executed/'+file.name,file)
    for file in ('engine/cpu/tcg/prepared_run.c','engine/cpu/tcg/prepared_run.h',
                 'engine/integration/qemu-static/publish_prepared_account_guard.py'):
        add('source/'+file,ROOT/file)
    output=args.output.resolve();output.mkdir(parents=True,exist_ok=False);archive=output/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as stream:
        for name,data in sorted(payload.items()):
            stream.writestr(name,data)
    save(output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        scope='Private single-active-CPU prepared accounting guard; unchanged production code',
        measuredWindows=56,pairsPerBackend=14,mmioStatesCompared=4,traceControls=7,wrongFirmwareControls=4,
        statistics=report['statistics'],candidateSha256=native['providerSha256'],compiledUnits=1,reusedObjects=721,
        promoted=False,grantsChanged=False,fullCorpusExecuted=False,pcLogsPublished=False,binaryPayloads=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':
    main()
