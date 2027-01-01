"""Relink the measured managed IRQ client with accepted-state invalidation.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
from prepare_compact_frame import replace
from test_service_api import sha,save,vc_environment


def session(body):
    own=Path(__file__).parent
    body='#include "live_accepted_state.h"\n#include <atomic>\n'+body
    body=replace(body,'    const LqLiveApi* liveApi=nullptr;',(own/'accepted_state_session.inc').read_text()+'\n    const LqLiveApi* liveApi=nullptr;')
    body=replace(body,'    if(!m_state->invalidateInput)return permit?-EAGAIN:0;',
        '    if(external)m_state->acceptedValid=false;\n    if(!m_state->invalidateInput)return permit?-EAGAIN:0;')
    body=replace(body,'return state->exitRequestsEnabled && state->cpu && state->api->request_exit(state->cpu);',
        'state->acceptedExitEpoch.fetch_add(1,std::memory_order_acq_rel);return state->exitRequestsEnabled && state->cpu && state->api->request_exit(state->cpu);')
    body=replace(body,'    std::lock_guard lock(m_state->requests);\n    if(m_state->cpu){',
        '''    m_state->acceptedValid=false;
    std::lock_guard lock(m_state->requests);
    if(m_state->cpu){
        if(m_state->acceptedApi && !m_state->acceptedPrinted){std::fprintf(stderr,"acceptedState={\\"calls\\":%llu,\\"pcHits\\":%llu,\\"idleHits\\":%llu,\\"cycleHits\\":%llu,\\"rejected\\":%llu}\\n",
            (unsigned long long)m_state->acceptedCalls,(unsigned long long)m_state->acceptedPcHits,(unsigned long long)m_state->acceptedIdleHits,(unsigned long long)m_state->acceptedCycleHits,(unsigned long long)m_state->acceptedRejected);m_state->acceptedPrinted=true;}''')
    old='    if(!rc){m_state->ingressApi=ingress;m_state->liveRevision=revision;}return rc;'
    body=replace(body,old,'''    if(!rc){m_state->ingressApi=ingress;m_state->liveRevision=revision;
        auto lookupAccepted=reinterpret_cast<LqAcceptedLookup>(GetProcAddress(static_cast<HMODULE>(m_state->module),"lq_test_live_accepted_api"));
        const auto* accepted=lookupAccepted?lookupAccepted(1):nullptr;
        if(!accepted || accepted->struct_size!=sizeof(*accepted) || accepted->version!=1 || !accepted->invoke)return -ENOTSUP;
        m_state->acceptedApi=accepted;m_state->verifyAccepted=std::getenv("LQEMU_TEST_VERIFY_ACCEPTED_STATE")!=nullptr;
    }return rc;''')
    # Always run Core permission checks before serving an accepted observation.
    body=replace(body,'return m_state->idleApi?m_state->idleApi->query(m_state->cpu,&result):-ENOTSUP;',
        'if(m_state->acceptedUsable(true)){++m_state->acceptedIdleHits;result=m_state->acceptedState.idle;return 0;}const int rc=m_state->idleApi?m_state->idleApi->query(m_state->cpu,&result):-ENOTSUP;if(!rc)m_state->cacheIdle(result);return rc;')
    body=replace(body,'return m_state->api->cycles(m_state->cpu,&value);',
        'if(m_state->acceptedUsable()){++m_state->acceptedCycleHits;value=m_state->acceptedState.cycles;return 0;}return m_state->api->cycles(m_state->cpu,&value);')
    body=replace(body,'return m_state->api->get_reg(m_state->cpu,reg,&value,&bits);',
        'if(reg==15 && m_state->acceptedUsable()){++m_state->acceptedPcHits;value=m_state->acceptedState.pc;bits=m_state->acceptedState.pc_bits;return 0;}return m_state->api->get_reg(m_state->cpu,reg,&value,&bits);')
    # These methods mutate without external=true. All other mutators invalidate
    # via accessStatus(true), including failures/refusals before a native call.
    for name in ('run','idle','liveExecute','liveResolve','liveRecover','beginCheckpointPrefix','commitCheckpointPrefix','beginCheckpoint','resolveCheckpoint','beginStep','finishStep','cancelStep','configureIoAdmission'):
        pattern=r'(int CheckedCpuSession::'+name+r'\([^{}]*\)\s*\{)'
        body,count=re.subn(pattern,lambda m:m[0]+'\n    if(!ownerStatus())m_state->acceptedValid=false;',body);assert count==1,(name,count)
    prefix='LqAcceptedRequest request{};LqAcceptedResponse response{};'
    old='int rc=m_state->liveApi->execute(m_state->cpu,future,budget,accepted,revision,sizeof(out),&out);'
    body=replace(body,old,prefix+'''request.operation=LQ_ACCEPTED_EXECUTE;request.flags=future;request.budget=budget;request.accepted=accepted;request.revision=revision;
    int rc=m_state->invokeAccepted(request,response);if(!rc)out=response.receipt;''')
    old='int rc=m_state->liveApi->resolve(m_state->cpu,token,commit,accepted,revision,sizeof(out),&out);'
    body=replace(body,old,prefix+'''request.operation=LQ_ACCEPTED_RESOLVE;request.flags=commit;request.token=token;request.accepted=accepted;request.revision=revision;
    int rc=m_state->invokeAccepted(request,response);if(!rc)out=response.receipt;''')
    old='int rc=m_state->ingressApi->recover(m_state->cpu,token,cutoff,accepted,revision,sizeof(out),&out);'
    body=replace(body,old,prefix+'''request.operation=LQ_ACCEPTED_RECOVER;request.token=token;request.cutoff=cutoff;request.accepted=accepted;request.revision=revision;
    int rc=m_state->invokeAccepted(request,response);if(!rc)out=response.receipt;''')
    old='int rc=m_state->ingressApi->write(m_state->cpu,address,data,length,accepted,revision,sizeof(out),&out);'
    body=replace(body,old,prefix+'''request.operation=LQ_ACCEPTED_WRITE;request.address=address;request.data=data;request.length=length;request.accepted=accepted;request.revision=revision;
    int rc=m_state->invokeAccepted(request,response);if(!rc)out=response.receipt;''')
    old='int rc=m_state->ingressApi->irq(m_state->cpu,line,level,m_state->liveClock(),m_state->liveRevision,sizeof(out),&out);'
    body=replace(body,old,prefix+'''request.operation=LQ_ACCEPTED_IRQ;request.address=line;request.length=level;request.accepted=m_state->liveClock();request.revision=m_state->liveRevision;
        int rc=m_state->invokeAccepted(request,response);if(!rc)out=response.receipt;''')
    old='return m_state->api->idle(m_state->cpu,maximum,&result);'
    body=replace(body,old,'''if(m_state->acceptedApi){
        LqAcceptedRequest request{};LqAcceptedResponse response{};request.operation=LQ_ACCEPTED_IDLE;request.budget=maximum;request.revision=m_state->liveRevision;
        m_state->lastLive={};int rc=m_state->invokeAccepted(request,response);if(!rc)result=response.idle_result;return rc;
    }return m_state->api->idle(m_state->cpu,maximum,&result);''')
    return body


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','template','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());prior=read(a.build);template=read(a.template)
    assert prior['passed'] and prior['minimumFutureUnits']==4 and template['passed'];protected={}
    for report in (prior,template):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report[group].items():assert sha(file)==digest,file;protected[file]=digest
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);commands=[];artifacts={};env=vc_environment()
    inputs={str(f.resolve()):sha(f) for f in (Path(__file__),a.build,a.template,Path(__file__).with_name('accepted_state_session.inc'),Path(__file__).with_name('live_accepted_state.h'))}
    header=out/'live_accepted_state.h';header.write_bytes(Path(__file__).with_name(header.name).read_bytes());artifacts[str(header)]=sha(header)
    # The minimum-four composition discards a startup forecast of length three.
    # Inject only after a forecast that the component can actually retain.
    header=out/'managed_live_frontier.hpp';header.write_bytes(replace((a.template.parent/header.name).read_text(),':units>2)',':units>=4)').encode());artifacts[str(header)]=sha(header)
    source=out/'live-session.cpp';source.write_bytes(session((a.template.parent/source.name).read_text()).encode());artifacts[str(source)]=sha(source)
    obj=out/'live-session.obj'
    def run(name,cmd):
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=str(log),sha256=sha(log)));save(out/'commands.json',commands)
        assert not r.returncode,(name,log.read_text(errors='replace')[-3000:]);return log.read_text(errors='replace')
    cmd=next(x['command'][:] for x in template['commands'] if x['name']=='compile-live-session');cmd[-1]=str(source)
    cmd=['/Fo'+str(obj) if x.startswith('/Fo') else '/Fd'+str(out/'session.pdb') if x.startswith('/Fd') else x for x in cmd];cmd.insert(1,'/I'+str(a.template.parent.resolve()))
    for line in run('compile-live-session',cmd).splitlines():
        match=re.match(r'Note: including file:\s+(.*)',line)
        if match:
            file=str(Path(match[1].strip()).resolve());expected={**protected,**artifacts};assert file in expected and sha(file)==expected[file],file;inputs[file]=sha(file)
    artifacts[str(obj)]=sha(obj);binaries={};components={}
    for name in ('planned-component','mmio-trace'):
        file=out/(name+'.cpp');file.write_bytes((a.build.parent/file.name).read_bytes());artifacts[str(file)]=sha(file)
        component=out/(name+'.obj');cmd=next(x['command'][:] for x in template['commands'] if x['name']=='compile-'+name);cmd[-1]=str(file)
        cmd=['/Fo'+str(component) if x.startswith('/Fo') else '/Fd'+str(out/(name+'.pdb')) if x.startswith('/Fd') else x for x in cmd];cmd.insert(1,'/I'+str(a.template.parent.resolve()))
        for line in run('compile-'+name,cmd).splitlines():
            match=re.match(r'Note: including file:\s+(.*)',line)
            if match:
                path=str(Path(match[1].strip()).resolve());expected={**protected,**artifacts};assert path in expected and sha(path)==expected[path],path;inputs[path]=sha(path)
        artifacts[str(component)]=sha(component);components[name]=component
    for name in ('benchmark','traced'):
        exe=out/(name+'.exe');mapfile=out/(name+'.map');cmd=next(x['command'][:] for x in prior['commands'] if x['name']=='link-'+name)
        assert sum(Path(x).name=='live-session.obj' for x in cmd)==1
        component='planned-component' if name=='benchmark' else 'mmio-trace'
        cmd=[str(obj) if Path(x).name=='live-session.obj' else str(components[component]) if Path(x).name==component+'.obj' else '/out:'+str(exe) if x.lower().startswith('/out:') else '/pdb:'+str(out/(name+'.pdb')) if x.lower().startswith('/pdb:') else '/implib:'+str(out/(name+'.lib')) if x.lower().startswith('/implib:') else '/MAP:'+str(mapfile) if x.startswith('/MAP:') else x for x in cmd]
        run('link-'+name,cmd);binaries[name]=str(exe)
        for file in (exe,mapfile):artifacts[str(file)]=sha(file)
    for file,digest in {**protected,**inputs}.items():assert sha(file)==digest,file
    report={k:v for k,v in prior.items() if k not in ('inputs','protected','artifacts','commands','binaries')}
    report.update(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,binaries=binaries,
        acceptedStateExperiment=True,sessionUnitsRebuilt=1,injectionMinimumUnits=4,componentUnitsRebuilt=2,otherPrivateClientUnitsReused=2,productionPromotion=False)
    save(out/'report.json',report);print(json.dumps(dict(passed=True,binaries=binaries)))


if __name__=='__main__':main()
