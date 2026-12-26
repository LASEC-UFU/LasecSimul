"""Replay accepted C/Core/Scheduler/editor executables with a new SDK build.
Compare full structured states/history; compiler and Core binaries are not rebuilt.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import time
from native_packet_sdk import sha, save
from test_context_retirement import verify


def main():
    if not __debug__:
        raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('reference','native','output'):
        p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args()
    reference,native_file,out=a.reference.resolve(),a.native.resolve(),a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    native=json.loads(native_file.read_text(encoding='utf-8'))
    verify(native)
    assert native['legacyDefinitionProviderSha256']==sha(native['legacyDefinitionProvider'])
    inputs={str(native_file):sha(native_file),str(Path(__file__).resolve()):sha(__file__)}
    protected={}
    old_native=json.loads((reference/'verification/native-with-legacy-report.json').read_text(encoding='utf-8'))
    protected[str(reference/'verification/native-with-legacy-report.json')]=sha(reference/'verification/native-with-legacy-report.json')
    replacements={Path(old_native['provider']).resolve():Path(native['provider']),
        Path(old_native['legacyDefinitionProvider']).resolve():Path(native['legacyDefinitionProvider'])}
    reports={}
    index={}
    for section in ('public','core','scheduler','editor'):
        f=reference/section/'report.json'
        r=json.loads(f.read_text(encoding='utf-8'))
        assert r['passed']
        protected[str(f)]=sha(f)
        reports[section]=r
        for group in ('inputs','protected','artifacts'):
            for name,h in r.get(group,{}).items():
                path=Path(name).resolve()
                index.setdefault(path,set()).add(h)

    def bind(f):
        f=Path(f).resolve()
        assert f in index and sha(f) in index[f],f
        protected[str(f)]=sha(f)
        return f

    commands,runs,histories=[],[],[]
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):
            env.pop(key)
    env['PATH']=str(Path(native['sdkRoot'])/'bin')+';'+env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK']='rational'

    def run(section,row):
        cmd=list(row['command'])
        settings=dict(row.get('environment',{}))
        selected=[]
        for position,value in enumerate(cmd):
            if Path(value).is_file():
                old=Path(value).resolve()
                if old in replacements:
                    cmd[position]=str(replacements[old]);selected.append(cmd[position])
                else:bind(old)
        for key,value in list(settings.items()):
            if key=='LQEMU_F411_EDITOR_HISTORY_OUT':
                settings[key]=str(out/('history-'+row['name']+'.json'))
            elif Path(value).is_file():
                old=Path(value).resolve()
                if old in replacements:
                    settings[key]=str(replacements[old]);selected.append(settings[key])
                else:bind(old)
        current=dict(env)
        current.update(settings)
        if section=='editor':
            current['NODE_PATH']=str(Path(__file__).resolve().parents[3]/'extension/node_modules')
        name=section+'-'+row['name']
        previous=reference/section/row['log']
        assert sha(previous)==row['logSha256']
        protected[str(previous)]=sha(previous)
        log=out/(name+'.log')
        wall=time.perf_counter()
        with log.open('wb') as stream:
            result=subprocess.run(cmd,cwd=row.get('cwd',reference),env=current,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,cwd=str(row.get('cwd',reference)),environment=settings,
            returncode=result.returncode,expected=row['returncode'],elapsedSeconds=time.perf_counter()-wall,
            log=log.name,logSha256=sha(log),selectedRebuiltProviders=selected))
        save(out/'commands.json',commands)
        assert result.returncode==row['returncode'],(name,log.read_text(errors='replace')[-3000:])
        body=log.read_text(encoding='utf-8',errors='replace')
        assert 'quarantined' not in body and 'shutdown failed' not in body,name
        return body,previous.read_text(encoding='utf-8',errors='replace'),settings

    for section in ('public','core','scheduler'):
        report=reports[section]
        names={r['name'] for r in report['cases' if section=='core' else 'runs']}
        for row in report['commands']:
            if row['name'] not in names:continue
            body,expected,_=run(section,row)
            if section=='public':
                prefixes=('io=','state=','rendezvousResult=','admissionLifecycle=')
            elif section=='scheduler':
                prefixes=('schedulerAdmission=',)
            else:
                prefixes=('CORE IO ADMISSION ',)
            actual=[line for line in body.splitlines() if line.startswith(prefixes)]
            before=[line for line in expected.splitlines() if line.startswith(prefixes)]
            assert actual and actual==before,(section,row['name'],'structured state differs')
            runs.append(dict(name=section+'-'+row['name'],kind=section,passed=True,allStructuredStatesEqual=True))
            save(out/'runs.json',runs)
    assert len(runs)==551
    editor=reports['editor']
    for row in editor['commands']:
        body,_,settings=run('editor',row)
        history=Path(settings['LQEMU_F411_EDITOR_HISTORY_OUT'])
        if row.get('expectedFailure'):
            assert 'AssertionError' in body and '+ []' in body and 'F411 EDITOR passed=1' not in body and not history.exists()
        else:
            assert 'F411 EDITOR passed=1 epochs=4 HAL=2' in body and 'GPIO=8 shutdown=clean' in body
            data=json.loads(history.read_text(encoding='utf-8'))
            assert data['epochs']==4 and len(data['histories'])==2
            for item in data['histories']:
                assert item['sha256']==editor['digitalHistorySha256'] and item['analogSha256']==editor['analogHistorySha256']
                assert item['rows']==item['analogRows']==601
            histories.append(data)
        runs.append(dict(name='editor-'+row['name'],kind='editor',passed=True,expectedFailure=bool(row.get('expectedFailure'))))
        save(out/'runs.json',runs)
    assert len(runs)==559 and sum(h['epochs'] for h in histories)==28
    for f,h in {**inputs,**protected}.items():
        assert sha(f)==h,f
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,commands=commands,runs=runs,
        provider=native['provider'],providerSha256=native['providerSha256'],processes=559,publicProcesses=96,
        coreProcesses=23,schedulerProcesses=432,editorProcesses=8,editorEpochs=28,histories=histories,
        allStructuredStatesEqual=True,digitalHistorySha256=editor['digitalHistorySha256'],analogHistorySha256=editor['analogHistorySha256'],
        clientBinariesReused=True,coreRebuilt=False,compilerInvoked=False,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,processes=559,editorEpochs=28)))


if __name__=='__main__':
    main()
