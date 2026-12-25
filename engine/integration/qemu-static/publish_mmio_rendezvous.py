# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish text evidence for the private pre-MMIO restart prototype."""
import argparse
from fractions import Fraction
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from test_service_api import ROOT, sha, save
from test_context_retirement import verify
from prototype_mmio_rendezvous import candidate


def main():
    if not __debug__:
        raise SystemExit('Run without Python -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('report','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();path=args.report.resolve();directory=path.parent
    report=json.loads(path.read_text());assert report['passed'] and report['diagnosticOnly']
    assert not report['productionGrantsChanged'] and not report['coreIntegration'] and not report['throughputMeasured']
    assert not report['fullAuditComplete'] and report['positiveProcesses']==96 and report['negativeProcesses']==68
    for group in ('inputs','protected','artifacts'):
        for file,digest in report[group].items():
            assert sha(file)==digest,file
    native_path=Path(report['nativeReport']);native=json.loads(native_path.read_text());verify(native)
    assert native['diagnosticHooks'] and native['recompiledUnits']==1 and native['reusedObjects']==721
    compiled=next(Path(row['command'][row['command'].index('-c')+1]) for row in native['commands'] if '-c' in row['command'] and Path(row['command'][row['command'].index('-c')+1]).name=='host_io.c')
    assert compiled.read_bytes()==candidate((ROOT/'engine/cpu/tcg/host_io.c').read_bytes())
    assert (compiled.parent/'mmio_rendezvous_probe.inc').read_bytes()==Path(__file__).with_name('mmio_rendezvous_probe.inc').read_bytes()
    runs=report['runs'];assert len(runs)==164
    payload={}

    def add(name,file):
        data=Path(file).read_bytes();data.decode('utf-8')
        assert b'\0' not in data and name not in payload,name
        payload[name]=data

    add('reports/experiment.json',path);add('reports/native.json',native_path)
    add('reports/commands.json',directory/'commands.json')
    commands={row['name']:row for row in report['commands']}
    for run in runs:
        command=commands[run['name']];log=directory/command['log'];body=log.read_text(encoding='utf-8')
        assert sha(log)==command['logSha256'] and command['returncode']==command['expected']
        lines=body.splitlines()
        for prefix,key in (('io=','events'),('state=','states')):
            assert [json.loads(line[len(prefix):]) for line in lines if line.startswith(prefix)]==run[key]
        result=json.loads(next(line.split('=',1)[1] for line in lines if line.startswith('rendezvousResult=')))
        assert result==run['result'] and result['handlesCleared']
        if run['kind'] in ('reference','disabled','deferred'):
            assert result['passed'] and not result['violation'] and result['reads']==2
            assert len(bytes.fromhex(result['ramHex']))==4096
            for state in run['states']:
                assert len(state['registers'])==17 and state['phase']<state['denominator']
                assert Fraction(state['ps'])+Fraction(state['phase'],state['denominator'])==Fraction(state['cycles']*10**12,run['hz'])
        elif run['kind']=='no-restore':
            assert not result['passed'] and 'cycles==stats[1]' in body
        elif run['kind']=='no-admission':
            assert not result['passed'] and result['violation'] and '!violation' in body
        else:
            assert run['kind']=='past-input-deadline' and run['variant']==7
            assert not result['passed'] and not result['irqInjected'] and 'cycles<=input_cycle' in body
        add('logs/'+log.name,log)
    for hz in (16000000,12000000):
      for variant in range(8):
        for backend in ('exclusive','service'):
            group={run['kind']:run for run in runs if (run['hz'],run['variant'],run['backend'])==(hz,variant,backend)}
            assert set(group)=={'reference','disabled','deferred','no-restore','no-admission'}|({'past-input-deadline'} if variant==7 else set())
            reference,disabled,deferred=(group[kind] for kind in ('reference','disabled','deferred'))
            assert reference['events']==disabled['events']==deferred['events'] and reference['states']==disabled['states']
            assert reference['result']['ramHex']==disabled['result']['ramHex']==deferred['result']['ramHex']
            assert deferred['result']['repeatedDenials']==(5 if variant==7 else 6 if variant==6 else 2 if variant==4 else 4)
            position=0
            for state in deferred['states']:
                while position<len(reference['states']) and reference['states'][position]!=state:position+=1
                assert position<len(reference['states'])
    for row in report['commands']:
        assert sha(directory/row['log'])==row['logSha256'] and row['returncode']==row['expected']
    add('source-executed/host_io.c',compiled);add('source-executed/mmio_rendezvous_probe.inc',compiled.parent/'mmio_rendezvous_probe.inc')
    for name in ('cpu_mmio_rendezvous.c','arm_mmio_rendezvous.S','prototype_mmio_rendezvous.py'):
        add('source-executed/'+name,directory/'source'/name)
    for name in ('host_io.c','host_io.h'):
        add('source-reference/'+name,ROOT/'engine/cpu/tcg'/name)
    add('source/publish_mmio_rendezvous.py',__file__)
    output=args.output.resolve();output.mkdir(parents=True,exist_ok=False);archive=output/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as stream:
        for name,data in sorted(payload.items()):stream.writestr(name,data)
    save(output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        scope='Private pre-MMIO restart proof, eight own Thumb patterns, two clocks and two owner paths',
        positiveProcesses=96,negativeProcesses=68,patterns=8,frequenciesHz=[16000000,12000000],
        candidateSha256=native['providerSha256'],recompiledNativeUnits=1,reusedObjects=721,
        registerStateAndFlagsCompared=True,finalRamBytesCompared=4096,exactClockCompared=True,
        repeatedDenialTested=True,irqAtPendingIoTested=True,externalInputHorizonTested=True,
        diagnosticOnly=True,productionGrantsChanged=False,coreIntegration=False,throughputMeasured=False,
        publicAbiTablesChanged=False,privateProbeExports=1,binaryPayloads=False,pcLogsPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
