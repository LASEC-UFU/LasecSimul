"""Replay F411 HAL DMA with the real peripheral capability forwarded by its tracer.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
from test_service_api import ROOT,sha,save
from test_context_retirement import verify
from replay_checked_hal import extract


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('core','native','baseline','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--memory-input',action='store_true')
    p.add_argument('--owned-memory',action='store_true')
    a=p.parse_args();native=json.loads(a.native.read_text(encoding='utf-8'))
    assert not a.owned_memory or a.memory_input
    reference=json.loads((a.baseline/'report.json').read_text(encoding='utf-8'))
    assert reference['passed'];verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    original=ROOT/'core/test/core/mcu/CheckedStm32HalIoTrace.hpp'
    source=ROOT/'core/test/core/mcu/CheckedF411HalDmaTest.cpp'
    helper=Path(__file__).with_name('link_current_core_client.py')
    inputs={str(f.resolve()):sha(f) for f in (a.core,a.native,a.baseline/'report.json',original,source,helper,Path(__file__))}
    body=original.read_text(encoding='utf-8')
    old='public CheckedAcceptedInputs,public CheckedMemorySource {'
    assert body.count(old)==1
    body='#include "mcu/lqemu/CheckedPeripheralAccess.hpp"\n'+body.replace(old,'public CheckedAcceptedInputs,public CheckedMemorySource,public CheckedPeripheralAccess {')
    old='    bool usesAcceptedInputs() const override {return true;}'
    assert body.count(old)==1
    body=body.replace(old,'''    bool bindCheckedPeripheralAccess(simulation::AcceptedAccessView view,Invalidate invalidate) override {
        return dynamic_cast<CheckedPeripheralAccess&>(*m_inner).bindCheckedPeripheralAccess(std::move(view),std::move(invalidate));
    }
    void releaseCheckedPeripheralAccess() override {dynamic_cast<CheckedPeripheralAccess&>(*m_inner).releaseCheckedPeripheralAccess();}
    std::optional<uint64_t> checkedPeripheralDeadline(uint64_t at) const override {return dynamic_cast<const CheckedPeripheralAccess&>(*m_inner).checkedPeripheralDeadline(at);}
'''+old)
    if a.memory_input:
        old='    void bindCheckedMemory('
        assert body.count(old)==1
        body=body.replace(old,'''    bool setCheckedMemoryAccessGuard(CheckedMemorySource::AccessGuard guard) override {
        return dynamic_cast<CheckedMemorySource&>(*m_inner).setCheckedMemoryAccessGuard(std::move(guard));
    }
    bool checkedMemoryInputReady() const override {return dynamic_cast<const CheckedMemorySource&>(*m_inner).checkedMemoryInputReady();}
'''+old)
    header=out/original.name;header.write_bytes(body.encode('utf-8'))
    fixture=out/source.name;fixture_body=source.read_text(encoding='utf-8')
    if a.owned_memory:
        fixture_body='#include "mcu/CheckedMemoryStorage.hpp"\n'+fixture_body
        old='auto image=mcu::loadCheckedFirmwareFile(file);';assert fixture_body.count(old)==1
        fixture_body=fixture_body.replace(old,'file.managedMemory=true;'+old)
        old='    uint8_t* ram=nullptr;std::weak_ptr<void> lease;for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);lease=m.owner;}CHECK(ram);'
        new='    std::shared_ptr<mcu::CheckedMemoryStorage> owned;uint32_t part=0;std::weak_ptr<void> lease;for(const auto& m:image.memory)if(m.base==0x20000000){CHECK(m.managed && !m.host && !m.owner && !m.bytes);owned=m.managed;part=m.managedRegion;lease=owned;}CHECK(owned);'
        assert fixture_body.count(old)==1;fixture_body=fixture_body.replace(old,new)
        old='    auto word=[&](unsigned i){uint32_t v;std::memcpy(&v,ram+4*i,4);return v;};'
        new='    auto word=[&](unsigned i){const auto bytes=owned->read(part,4*i,4);uint32_t v;std::memcpy(&v,bytes.data(),4);return v;};'
        assert fixture_body.count(old)==1;fixture_body=fixture_body.replace(old,new)
        assert fixture_body.count('component->stopFirmware();')==1 and fixture_body.count('session.stopSimulation();')==2
        fixture_body=fixture_body.replace('component->stopFirmware();','owned.reset();component->stopFirmware();')
        fixture_body=fixture_body.replace('session.stopSimulation();','owned.reset();session.stopSimulation();')
    fixture.write_bytes(fixture_body.encode('utf-8'))
    command=[sys.executable,'-B',str(helper),'--core',str(a.core.resolve()),'--source',str(fixture),'--output',str(out/'client')]
    log=out/'build-client.log'
    with log.open('wb') as stream:subprocess.run(command,cwd=ROOT,stdout=stream,stderr=subprocess.STDOUT,check=True,timeout=240)
    client_path=out/'client/report.json';client=json.loads(client_path.read_text(encoding='utf-8'))
    inputs[str(client_path)]=sha(client_path)
    artifacts={str(f):sha(f) for f in (log,header,fixture)}
    commands=[dict(name='build-client',command=command,log=str(log),returncode=0)];cases=[]
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    rows=[row for row in reference['commands'] if row['name'].startswith('f411-dma-')]
    assert len(rows)==28
    for old in rows:
        name=old['name'];command=old['command'].copy()
        for file in command[2:4]:inputs[str(Path(file).resolve())]=sha(file)
        previous=a.baseline/(name+'.log');inputs[str(previous.resolve())]=sha(previous)
        command[:2]=[client['binaries']['normal'],native['provider']]
        env['LASECSIMUL_LQEMU_CLOCK']=old['clock'];log=out/(name+'.log')
        with log.open('wb') as stream:
            result=subprocess.run(command,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=45)
        commands.append(dict(name=name,command=command,returncode=result.returncode,log=str(log)))
        artifacts[str(log)]=sha(log);save(out/'commands.json',commands)
        assert not result.returncode,(name,log)
        expected=extract(previous);assert expected and extract(log)==expected,name
        cases.append(dict(name=name,baselineTraceEqual=True))
    verify(native)
    for group in ('inputs','protected','artifacts'):
        for file,digest in client[group].items():assert sha(file)==digest,file
    for file,digest in inputs.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,cases=cases,
        functionalProcesses=len(cases),baselineTracesEqual=True,peripheralCapabilityForwarded=True,
        memoryCapabilityForwarded=a.memory_input,
        ownedMemoryStorageImplemented=a.owned_memory,guardedRamObservations=a.owned_memory,
        currentCoreObjectGraph=True,futureTimeAccepted=False))
    print(json.dumps(dict(passed=True,functionalProcesses=len(cases),peripheralCapabilityForwarded=True)))


if __name__=='__main__':main()
