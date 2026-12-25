"""Compare checked CPU observer/cancellation ordering with empty-pump elision.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,re,subprocess
from pathlib import Path
from test_service_scheduler import ROOT,SOURCES,INCLUDES,closure,vc_environment,sha,save
MODES=[('observer','1'),('observer','0'),('progress-stop','0'),('queued-stop','0'),
       ('external-stop','0'),('external-admission','0'),('external-read','0'),('external-idle','0'),('clock','0'),('clock','1')]

def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('provider','descriptor','fractional','output'):p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--compiler',choices=('gcc','msvc','both'),default='both')
    p.add_argument('--backend',choices=('exclusive','service','both'),default='exclusive')
    p.add_argument('--smoke',action='store_true');p.add_argument('--jobs',type=int,default=2)
    p.add_argument('--mode',choices=sorted({m for m,_ in MODES}),action='append')
    p.add_argument('--control',choices=('none','drop-stop-wake'),default='none')
    p.add_argument('--reuse-binaries',type=Path,help='Accepted positive report; verify compiled source/provider hashes before reuse')
    a=p.parse_args();assert 1<=a.jobs<=2;a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False)
    if a.control!='none':assert a.smoke and a.mode==['external-stop'],'negative control requires --smoke --mode external-stop'
    test=ROOT/'engine/tests/core_empty_pump.cpp';inputs=closure()
    inputs.update({str(f.resolve()):sha(f) for f in (test,Path(__file__).resolve(),a.provider,a.descriptor,a.fractional)})
    reused={}
    if a.reuse_binaries:
        assert a.control=='none';prior=json.loads(a.reuse_binaries.read_text());assert prior['passed'] and prior.get('control','none')=='none'
        for f,h in prior['inputs'].items():
            if Path(f)!=Path(__file__).resolve():assert sha(f)==h,f
        assert prior['inputs'][str(test)]==sha(test)
        reused=dict(report=str(a.reuse_binaries.resolve()),sha256=sha(a.reuse_binaries),priorRunnerSha256=prior['inputs'][str(Path(__file__).resolve())])
        inputs[str(a.reuse_binaries.resolve())]=sha(a.reuse_binaries)
    save(a.output/'inputs.json',inputs);commands=[];cases=[];mismatches=[];binaries={};negativeControls=0;elisionCounts=[];backendTraces={}
    (a.output/'runner.py.txt').write_bytes(Path(__file__).read_bytes());(a.output/'core_empty_pump.cpp.txt').write_bytes(test.read_bytes())
    def run(cmd,name,env,expected=0):
        row=dict(name=name,command=cmd,skipEmptyPump=env.get('LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP'),returncode=None)
        commands.append(row);save(a.output/'commands.json',commands)
        with (a.output/(name+'.log')).open('wb') as f:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=120)
        row['returncode']=r.returncode;row['expectedReturncode']=expected;row['logSha256']=sha(a.output/(name+'.log'));save(a.output/'commands.json',commands);assert r.returncode==expected,(name,r.returncode,expected)
        return (a.output/(name+'.log')).read_text(errors='replace')
    project=a.output/'project';project.mkdir()
    sources=[*[ROOT/n for n in SOURCES],ROOT/'core/src/simulation/Scheduler.cpp',test]
    mutation={}
    if a.control=='drop-stop-wake':
        source=ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp';text=source.read_text(encoding='utf-8')
        anchor='if(requested)try{wakeForInput();}catch(...){}return requested;';assert text.count(anchor)==1
        private=a.output/'private-scheduler.cpp';private.write_text(text.replace(anchor,'return requested; /* deliberate missing owner wake */'),encoding='utf-8',newline='\n')
        (a.output/'private-scheduler.cpp.txt').write_bytes(private.read_bytes());mutation=dict(name=a.control,sha256=sha(private))
        sources=[private if f==source else f for f in sources]
    (project/'CMakeLists.txt').write_text('\n'.join(['cmake_minimum_required(VERSION 3.20)','project(EmptyPump LANGUAGES C CXX)',
        'set(CMAKE_C_STANDARD 11)','set(CMAKE_CXX_STANDARD 20)','if(MSVC)','add_compile_options(/EHsc)','endif()',
        'add_executable(ordering '+' '.join('"'+f.as_posix()+'"' for f in sources)+')',
        'target_include_directories(ordering PRIVATE '+' '.join('"'+f.as_posix()+'"' for f in [*INCLUDES,ROOT/'core/src/mcu/lqemu'])+')',
        'if(MINGW)','target_link_options(ordering PRIVATE -municode)','endif()'])+'\n',encoding='utf-8',newline='\n')
    for compiler in (('gcc','msvc') if a.compiler=='both' else (a.compiler,)):
        env=vc_environment() if compiler=='msvc' else dict(os.environ)
        for key in list(env):
            if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
        build=(a.reuse_binaries.parent if a.reuse_binaries else a.output)/('build-'+compiler)
        flags=['-DCMAKE_C_COMPILER=cl','-DCMAKE_CXX_COMPILER=cl'] if compiler=='msvc' else [
            '-DCMAKE_C_COMPILER=C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe','-DCMAKE_CXX_COMPILER=C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe']
        if not a.reuse_binaries:
            run(['cmake','-S',str(project),'-B',str(build),'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',*flags],'configure-'+compiler,env)
            run(['cmake','--build',str(build),'-j',str(a.jobs)],'build-'+compiler,env)
        binary=build/'ordering.exe';binaries[compiler]=sha(binary)
        if a.reuse_binaries:assert binaries[compiler]==prior['binaries'][compiler]
        inputs[str(binary.resolve())]=binaries[compiler];save(a.output/'inputs.json',inputs)
        env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1')
        for backend in (('exclusive','service') if a.backend=='both' else (a.backend,)):
            for hz,desc in ((16000000,a.descriptor),) if a.smoke else ((16000000,a.descriptor),(12000000,a.fractional)):
                for origin in ('0',) if a.smoke else ('0','123456789'):
                    for factor in ('0',) if a.smoke else ('1','1.5','2','2.5','3','0'):
                        for mode,settled in [item for item in MODES if not a.mode or item[0] in a.mode]:
                            common=f'{compiler}-{hz}-{origin}-{factor}-{mode}-{settled}'
                            key=common+'-'+backend;traces=[];metrics=[]
                            for skip in ('0','1','default'):
                                if skip=='default':env.pop('LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP',None)
                                else:env['LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP']=skip
                                negative=a.control!='none' and skip!='0'
                                text=run([str(binary),str(a.provider),str(desc),factor,origin,mode,settled,backend],key+'-'+skip,env,1 if negative else 0)
                                assert 'quarantined' not in text and 'cleanup failed' not in text,text
                                if negative:
                                    assert 'scheduler.nowNs()==stopAt' in text,'negative failed for an unrelated reason';negativeControls+=1
                                else:
                                    traces.append(next(s for s in text.splitlines() if s.startswith('emptyPumpTrace=')))
                                    match=re.search(r'emptyPumpMetrics events=(\d+) steps=(\d+)',text);assert match,key
                                    metrics.append(tuple(map(int,match.groups())))
                            cases.append(key)
                            if a.control=='none' and any(trace!=traces[0] for trace in traces[1:]):mismatches.append(dict(case=key,traces=traces))
                            if a.control=='none':
                                assert metrics[1]==metrics[2],(key,metrics)
                                if common in backendTraces and backendTraces[common]!=traces[0]:mismatches.append(dict(case=common,backendsDiffer=True))
                                backendTraces[common]=traces[0]
                                elisionCounts.append(dict(case=key,backend=backend,disabled=metrics[0],enabled=metrics[1],default=metrics[2]))
    for f,h in inputs.items():assert sha(f)==h,f
    if mutation:assert sha(private)==mutation['sha256']
    if a.control!='none':assert negativeControls
    observed=any(row['default'][0]<row['disabled'][0] for row in elisionCounts)
    if a.control=='none' and (not a.mode or 'progress-stop' in a.mode):assert observed,'default elision was not exercised'
    save(a.output/'report.json',dict(passed=not mismatches,cases=cases,mismatches=mismatches,inputs=inputs,binaries=binaries,sameBinary=True,smoke=a.smoke,
         control=a.control,negativeControls=negativeControls,mutation=mutation,reusedBinaries=reused,defaultExercised=True,modes=['0','1','default'],
         backends=a.backend,crossBackendTracesCompared=a.backend=='both',elisionCounts=elisionCounts,elisionObserved=observed))
    print(json.dumps(dict(output=str(a.output),cases=len(cases),mismatches=len(mismatches))))
    if mismatches:raise SystemExit(1)
if __name__=='__main__':main()
