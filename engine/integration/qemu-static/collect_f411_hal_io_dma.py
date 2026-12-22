"""Verify F411 HAL UART/TIM/DMA circuit traces and publish only own text.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,re,subprocess,zipfile
from pathlib import Path
from test_service_api import ROOT,sha,save
from checked_f401_hal_oracle import field
import checked_f411_hal_io_oracle as io
import checked_f411_hal_dma_oracle as dma
import checked_f401_hal_io_oracle as ref_io
import checked_f401_hal_dma_oracle as ref_dma

def main():
    if not __debug__:raise SystemExit('Circuit evidence requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--accepted',type=Path,required=True)
    p.add_argument('--attempt',type=Path,action='append',default=[]);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    report=json.loads((a.accepted/'report.json').read_text());assert report['passed'] and len(report['cases'])==41
    epoch=json.loads((a.accepted/'epoch.json').read_text())
    for key in ('sources','external','protected'):
        for name,digest in epoch[key].items():assert sha(ROOT/name if key=='sources' else name)==digest,name
    vendor=json.loads((a.accepted/'vendor-inputs.json').read_text())
    for name,digest in vendor.items():assert sha(ROOT/name)==digest,name
    traces={};baselines={};texts={}
    for factor in ('1','1.5','2','2.5','3','0'):
        for origin in ('0','123456789'):
            for kind,mode in [('io','normal'),('dma','normal'),('dma','fifo')]:
                name='f411-'+kind+'-'+mode+'-'+factor+'-'+origin;text=(a.accepted/(name+'.log')).read_text()
                result=(io if kind=='io' else dma).verify(dict(output=text,mode=mode,clock='rational'))
                labels=['ioRam','ioEdges','ioWrites','ioReads','ioIrqs','ioClock']+(['ioInvalidations'] if kind=='dma' else [])
                trace={label:field(text,label) for label in labels};key=kind+'-'+mode
                if key not in baselines:baselines[key]=trace;texts[key]=text
                assert trace==baselines[key],('factor/origin trace changed',name);traces[name]=result
    for kind,mode in [('io','stop'),('io','disconnected'),('dma','stop'),('dma','disconnected'),('dma','wrong')]:
        name='f411-'+kind+'-'+mode;traces[name]=(io if kind=='io' else dma).verify(dict(output=(a.accepted/(name+'.log')).read_text(),mode=mode,clock='rational'))
    for kind in ('io','dma'):
        name='f411-'+kind+'-unsupported';traces[name]=(io if kind=='io' else dma).verify(dict(output=(a.accepted/(name+'.log')).read_text(),mode='unsupported',clock='legacy'))
    for kind,mode in [('io','normal'),('io','stop'),('dma','normal'),('dma','fifo'),('dma','stop')]:
        name='reference-f401-'+kind+'-'+mode
        traces[name]=(ref_io if kind=='io' else ref_dma).verify(dict(output=(a.accepted/(name+'.log')).read_text(),mode=mode,clock='rational'))
    def shift_irq(text,line):
        pattern=re.compile(r'(?<!\d)'+str(line)+r':1@(\d+)')
        return pattern.sub(lambda match:str(line)+':1@'+str(int(match[1])+1),text,count=1)
    def bad_dma_route(text):
        pattern=re.compile(r'9:1:160:(\d+):4@(\d+)')
        changed=False
        def change(match):
            nonlocal changed
            value=int(match[1])
            if changed or not value&1:return match[0]
            changed=True;return '9:1:160:'+str((value&~(7<<25))|(3<<25))+':4@'+match[2]
        result=pattern.sub(change,text);assert changed;return result
    normal=texts['io-normal'];direct=texts['dma-normal'];fifo=texts['dma-fifo']
    invalidations=field(fifo,'ioInvalidations');bad_range=invalidations.replace(':4',':1',1)
    controls=[('ram',io,'normal',normal,normal.replace('ioRam=1092412993,','ioRam=1092412992,')),
        ('clock',io,'normal',normal,normal.replace('ioClock=100000000@','ioClock=99999999@')),
        ('baud',io,'normal',normal,normal.replace('4:2:8:50:4@','4:2:8:49:4@')),
        ('timer-prescaler',io,'normal',normal,normal.replace('5:2:40:99:4@','5:2:40:98:4@')),
        ('timer-admission-1ns',io,'normal',normal,shift_irq(normal,28)),
        ('rx-admission-1ns',io,'normal',normal,shift_irq(normal,38)),
        ('dma-channel',dma,'normal',direct,bad_dma_route(direct)),
        ('dma-irq-1ns',dma,'normal',direct,shift_irq(direct,17)),
        ('fifo-invalidation',dma,'fifo',fifo,fifo.replace('ioInvalidations='+invalidations,'ioInvalidations='+bad_range)),
        ('wire-edge',dma,'normal',direct,direct.replace('ioEdges=1@','ioEdges=0@'))]
    rejected={}
    for name,module,mode,original,text in controls:
        assert text!=original,name
        try:module.verify(dict(output=text,mode=mode,clock='rational'))
        except AssertionError:rejected[name]=True
        else:raise AssertionError(('negative oracle accepted',name))
    save(a.accepted/'oracle-results.json',dict(passed=True,traces=traces,negativeOracleRejections=rejected))
    a.output.mkdir(parents=True,exist_ok=False);entries={}
    with zipfile.ZipFile(a.output/'evidence.zip','w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        def add(source,name):
            data=source.read_bytes();assert b'\x00' not in data;z.writestr(name,data);entries[name]=sha(source)
        for source in sorted(a.accepted.rglob('*')):
            rel=source.relative_to(a.accepted)
            if source.is_file() and rel.parts[0]!='build' and source.suffix in ('.json','.log','.txt','.py'):add(source,'accepted/'+rel.as_posix())
        for i,folder in enumerate(a.attempt):
            assert folder.is_dir(),folder
            for source in sorted(folder.glob('*')):
                if source.is_file() and source.suffix in ('.json','.log','.txt','.py'):add(source,f'attempt-{i}/'+source.name)
        add(Path(__file__),'collector.py')
        for name in ('checked_f411_hal_io_oracle.py','checked_f411_hal_dma_oracle.py','checked_f401_hal_io_oracle.py','checked_f401_hal_dma_oracle.py','checked_f401_hal_oracle.py'):
            add(Path(__file__).with_name(name),'oracles/'+name)
    changes=subprocess.check_output(['git','diff','--name-only'],cwd=ROOT,text=True).splitlines()+subprocess.check_output(['git','ls-files','--others','--exclude-standard'],cwd=ROOT,text=True).splitlines()
    save(a.output/'manifesto.json',dict(passed=True,head=epoch['head'],providerSha256=report['providerSha256'],nativeRebuilt=False,
        coreFreshBuild=True,positiveCases=36,behaviorCases=5,unsupportedCases=2,referenceF401Cases=5,
        equalFactorAndOriginTraces=True,negativeOracleRejections=10,profiles=report['profiles'],
        published={name:sha(ROOT/name) for name in changes if name in epoch['sources']},protected=epoch['protected'],vendorInputs=vendor,
        accepted=str(a.accepted.resolve()),oracleDiagnostics=[str(path.resolve()) for path in a.attempt],entries=entries,
        evidenceSha256=sha(a.output/'evidence.zip'),binaries={p.name:sha(p) for p in (a.accepted/'build').glob('*.exe')}))
    print(json.dumps(dict(passed=True,evidenceSha256=sha(a.output/'evidence.zip'),positiveCases=36,negativeControls=10)))
if __name__=='__main__':main()
