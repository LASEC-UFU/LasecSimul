"""Compare every published HAL/UART/ADC/cohort trace, not only pass banners.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from test_service_api import ROOT,sha,save


def semantic(body):
    prefixes=('hal','ioRam=','ioEdges=','ioWrites=','ioReads=','ioIrqs=','ioInvalidations=','ioClock=',
        'UART TRACE ','UART STATE ','UART MONITOR ','ARDUINO TRACE ','ARDUINO STATE ',
        'XTENSA DUAL CIRCUIT ','XTENSA DUAL CORE ','AVR clock C/Core:','Checked ', 'ARDUINO UART ')
    return [s.strip() for s in body.splitlines() if s.startswith(prefixes)]


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--report',type=Path,action='append',required=True)
    p.add_argument('--output',type=Path,required=True);a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(Path(__file__).resolve()):sha(__file__)};rows=[];matrices={};commands=[]
    hal_dir=ROOT/'docs/auditoria/execucao/r04-clock-compare'
    hm=json.loads((hal_dir/'manifesto.json').read_text());archive=hal_dir/hm['archive']
    assert sha(archive)==hm['archiveSha256'];inputs[str(archive)]=sha(archive)
    with zipfile.ZipFile(archive) as z:hal=json.loads(z.read('reports/hal.json'))
    ap=ROOT/'docs/auditoria/execucao/r07-avr-relogio-c-core/manifesto.json'
    avr=json.loads(ap.read_text());inputs[str(ap)]=sha(ap)
    sp=ROOT/'docs/auditoria/execucao/r09-sam-monitor-storage/manifesto.json'
    sm=json.loads(sp.read_text());sam_path=Path(sm['reports']['campaign']['path'])
    assert sha(sam_path)==sm['reports']['campaign']['sha256'];sam=json.loads(sam_path.read_text())
    inputs[str(sp)]=sha(sp);inputs[str(sam_path)]=sha(sam_path)
    xp=ROOT/'docs/auditoria/execucao/r06-xtensa-dois-cores/manifesto.json'
    xm=json.loads(xp.read_text());xtensa_path=Path(xm['campaigns']['core'])
    assert sha(xtensa_path)==xm['files']['core-report.json'];xtensa=json.loads(xtensa_path.read_text())
    inputs[str(xp)]=sha(xp);inputs[str(xtensa_path)]=sha(xtensa_path)
    oracle_inputs={kind:{Path(f).resolve():digest for f,digest in report['inputs'].items()}
        for kind,report in {'hal':hal,'avr':avr,'sam':sam,'xtensa':xtensa}.items()}
    sources={p.stem.lower():p for p in (ROOT/'core/test/core/mcu').glob('*.cpp')};source_bindings={}
    for path in a.report:
        report=json.loads(path.read_text(encoding='utf-8'));assert report['passed'] and not report['smoke']
        inputs[str(path.resolve())]=sha(path);corpus=path.parent/'corpus.json';inputs[str(corpus)]=sha(corpus)
        cases={c['name']:c for c in json.loads(corpus.read_text(encoding='utf-8'))}
        emitted={c['name']:c for c in report['commands']};matrix={}
        assert len(cases)==len(report['runs'])==131
        for row in report['runs']:
            name=row['name'];case=cases[name];command=emitted[name];log=path.parent/command['log']
            source=sources[case['target'].replace('_','')]
            assert sha(source)==oracle_inputs[case['kind']][source.resolve()]==report['inputs'][str(source)],source
            source_bindings[str(source)]=sha(source)
            assert command['returncode']==0 and command['command'][1:]==case['command'][1:]
            assert sha(log)==command['logSha256'];inputs[str(log)]=sha(log)
            reference=Path(case['reference']);assert sha(reference)==report['protected'][str(reference)]==case['referenceSha256']
            inputs[str(reference)]=sha(reference)
            expected=semantic(reference.read_text(encoding='utf-8',errors='replace'));observed=semantic(log.read_text(encoding='utf-8',errors='replace'))
            assert expected and observed,(name,'no semantic fields or completion banner')
            assert expected==observed,(name,expected[:2],observed[:2])
            digest=hashlib.sha256('\n'.join(observed).encode('utf-8')).hexdigest();matrix[name]=digest
            rows.append(dict(compiler=report['compiler'],name=name,kind=case['kind'],fields=len(observed),sha256=digest,
                epochs=case['epochs'],cores=case['cores'],passed=True))
        matrices[report['compiler']]=matrix
    if len(matrices)>1:
        assert set(matrices)=={'gcc','msvc'} and matrices['gcc']==matrices['msvc']
    save(out/'report.json',dict(passed=True,inputs=inputs,rows=rows,matrices=matrices,compilers=list(matrices),oracleSources=source_bindings,
        crossCompilerEqual=len(matrices)==2,testsReexecuted=False,physicalBoardAcceptance=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,cases=len(rows),crossCompilerEqual=len(matrices)==2)))


if __name__=='__main__':main()
