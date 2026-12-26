"""Read declared-input evidence without loading or executing native binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import re
import statistics
from pathlib import Path
from zipfile import ZipFile


def verify(directory):
    if not __debug__:
        raise RuntimeError('Run without -O')
    manifest = json.loads((directory / 'manifesto.json').read_text(encoding='utf-8'))
    archive = directory / manifest['archive']
    assert hashlib.sha256(archive.read_bytes()).hexdigest() == manifest['archiveSha256']
    with ZipFile(archive) as bundle:
        assert len(bundle.namelist()) == len(set(bundle.namelist()))
        assert set(bundle.namelist()) == set(manifest['entrySha256'])
        payload = {name: bundle.read(name) for name in bundle.namelist()}
    for name, data in payload.items():
        assert hashlib.sha256(data).hexdigest() == manifest['entrySha256'][name], name
        data.decode('utf-8')
        assert b'\0' not in data
    reports = {name: json.loads(payload['reports/' + name + '.json'])
               for name in ('campaign', 'main', 'editor', 'ctest')}
    assert all(report['passed'] for report in reports.values())
    campaign, main, editor, ctest = (reports[name] for name in ('campaign', 'main', 'editor', 'ctest'))
    borrowed = campaign.get('borrowedMemoryBarrierImplemented', False)
    cpu = campaign.get('cpuAccessBarrierImplemented', False)
    command_input=campaign.get('commandInputImplemented',False)
    peripheral=campaign.get('peripheralInputsPrepared',False)
    memory_input=campaign.get('memoryControllerInputsPrepared',False)
    owned=campaign.get('ownedMemoryStorageImplemented',False)
    assert not cpu or borrowed
    assert not command_input or cpu
    assert not peripheral or command_input
    assert not memory_input or peripheral
    assert not owned or memory_input
    if borrowed:
        reports.update({name:json.loads(payload['reports/'+name+'.json'])
                        for name in ('dma','dma-client','dma-reference','performance','irq-client','irq-reference')})
        assert all(report['passed'] for report in reports.values())
    functional, negative = (148, 9) if borrowed else (114, 6)
    if cpu:functional+=18;negative+=2
    if command_input:functional+=20;negative+=4
    if peripheral:functional+=2;negative+=3
    if memory_input:functional+=2;negative+=3
    if owned:functional+=2;negative+=2
    assert campaign['functionalProcesses'] == functional and campaign['negativeControls'] == negative
    assert campaign['inputDomainScenarios'] == 66 and campaign['inputSourceRaces'] == 400
    assert campaign['acceptedScenarios'] == 280 and campaign['ingressRaces'] == 4000
    assert campaign['declaredInputWindowsImplemented'] and not campaign['futureTimeAccepted']
    assert not campaign['continuousBatchReservationImplemented'] and not campaign['throughputMeasured']
    expected_mutants = {'omit-validation', 'omit-participant', 'allow-future',
                        'missing-input-kind', 'omit-input-cancel', 'accept-stale-input'}
    if borrowed:
        expected_mutants |= {'omit-borrowed-block', 'early-borrowed-open', 'omit-memory-guard'}
    if cpu:expected_mutants |= {'omit-cpu-barrier','reuse-retired-permit'}
    if command_input:expected_mutants |= {'omit-command-ingress','omit-command-access','publish-applying-commands','accept-future-interval'}
    if peripheral:expected_mutants |= {'omit-input-preparation','late-input-preparation','release-reserved-peripherals'}
    if memory_input:expected_mutants |= {'ignore-pending-memory-writes','ignore-memory-owner','ignore-memory-guard'}
    if owned:expected_mutants |= {'borrow-owned-storage-input','ignore-owned-read-permission'}
    assert set(campaign['mutants']) == expected_mutants
    commands = {row['name']: row for row in campaign['commands']}
    assert len(commands) == len(campaign['commands'])

    def log(name):
        row = commands[name]
        entry = manifest['campaignLogs'][name]
        data = payload[entry]
        assert hashlib.sha256(data).hexdigest() == campaign['artifacts'][row['log']]
        return row, data.decode('utf-8')

    assert len(campaign['cases']) == functional
    seen = set()
    for case in campaign['cases']:
        assert case['compiler'] in ('gcc', 'msvc')
        assert case['kind'] in {'accepted', 'inputdomain', 'nativedomain', 'nativeaccess', 'nativecommit',
                                'accessinterrupt', 'access', 'interrupt', 'poll', 'frontier', 'retention', 'general',
                                'borrowedview', 'memoryguard', 'nativeborrowed', 'nativecpuaccess','commandinput','nativecommands','preparedinputs','memoryinputs','ownedstorage'}
        kind = case['kind']
        if kind == 'accepted':
            suffix = 'accepted-' + str(case['repeat'])
        elif kind == 'inputdomain':
            suffix = 'input-domain'
        elif kind=='commandinput':suffix='command-input'
        elif kind=='preparedinputs':suffix='prepared-inputs'
        elif kind=='memoryinputs':suffix='memory-inputs'
        elif kind=='ownedstorage':suffix='owned-storage'
        elif kind in ('borrowedview', 'memoryguard'):
            suffix = kind
        elif kind in ('nativeaccess', 'nativecommit', 'nativedomain', 'nativeborrowed', 'nativecpuaccess','nativecommands'):
            prefix = {'nativedomain':'native-domain', 'nativeborrowed':'native-borrowed','nativecpuaccess':'native-cpu-access','nativecommands':'native-command'}.get(kind,kind)
            suffix = f"{prefix}-{case['hz']}-{case['mode']}"
        else:
            suffix = 'regression-' + kind
        name = case['compiler'] + '-' + suffix
        assert name not in seen
        seen.add(name)
        row, body = log(name)
        assert row['returncode'] == 0
        if kind == 'accepted':
            assert 'scenarios=14 ingressRaces=200 futureTimeAccepted=0' in body
        if kind in ('nativeaccess', 'nativecommit'):
            assert 'RAM=128KiB registers=16 exactClock=1' in body
    for compiler in ('gcc', 'msvc'):
        row, body = log(compiler + '-input-domain')
        assert row['returncode'] == 0
        assert 'scenarios=33 sourceRaces=200 futureTimeAccepted=0' in body
        for hz in (12000000, 16000000, 168000000):
            for mode in ('closed', 'change', 'unknown', 'stale', 'missing'):
                row, body = log(f'{compiler}-native-domain-{hz}-{mode}')
                runs, writes = int(mode in ('closed', 'change')), int(mode == 'change')
                marker = (f'hz={hz} RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0 '
                          f'privateRuns={runs} acceptedWrites={writes}')
                assert row['returncode'] == 0 and marker in body
                assert 'RCU callbacks drained and thread joined; pending=0' in body
    for name in expected_mutants:
        row, body = log('gcc-negative-' + name)
        assert row['returncode'] == 1
        marker = ('input domain line' if name in {'missing-input-kind', 'omit-input-cancel', 'accept-stale-input'}
                  else 'borrowed access line' if name in {'omit-borrowed-block', 'early-borrowed-open','reuse-retired-permit'}
                  else 'Causal inputs' if name=='omit-cpu-barrier'
                  else 'command input line' if name in {'omit-command-ingress','omit-command-access','publish-applying-commands','accept-future-interval'}
                  else 'prepared inputs line' if name in {'omit-input-preparation','late-input-preparation','release-reserved-peripherals'}
                  else 'memory inputs line' if name in {'ignore-pending-memory-writes','ignore-memory-owner','ignore-memory-guard'}
                  else 'owned memory line' if name in {'borrow-owned-storage-input','ignore-owned-read-permission'}
                  else 'memory guard line' if name == 'omit-memory-guard' else 'accepted commit line')
        assert marker in body
    if borrowed:
        assert campaign['nativeBorrowedMemoryProcesses'] == 30
        for compiler in ('gcc', 'msvc'):
            assert 'scenarios=6 failedRestoreClosed=1 lifetime=1' in log(compiler+'-borrowedview')[1]
            assert 'privateRead=denied privateWrite=denied preflight=denied aliases=2 acceptedWrite=1 lifetime=1' in log(compiler+'-memoryguard')[1]
            for hz in (12000000,16000000,168000000):
                for mode in ('read','write','drain','preflight','restore-fail'):
                    row, body = log(f'{compiler}-native-borrowed-{hz}-{mode}')
                    marker = (f'hz={hz} RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0 '
                              'privateReadsExposed=0 privateWrites=0 acceptedWrites=1 '
                              f'restoreAttempts={2 if mode=="restore-fail" else 1}')
                    assert row['returncode'] == 0 and marker in body
                    assert 'RCU callbacks drained and thread joined; pending=0' in body
    if cpu:
        assert campaign['nativeCpuAccessProcesses']==18
        bundle=json.loads(payload['reports/bundle.json']);relocated=json.loads(payload['reports/relocated-editor.json'])
        reports.update(bundle=bundle,**{'relocated-editor':relocated})
        assert bundle['passed'] and relocated['passed'] and bundle['runtimeFiles']==2
        assert relocated['epochs']==28 and relocated['baselineHistoriesEqual'] and relocated['sdkPathRemoved']
        assert relocated['core']==bundle['core'] and relocated['provider']==bundle['provider']
        assert relocated['histories']==editor['histories']
        assert hashlib.sha256(payload['reports/main.json']).hexdigest() in bundle['inputs'].values()
        assert hashlib.sha256(payload['reports/editor.json']).hexdigest() in bundle['inputs'].values()
        assert hashlib.sha256(payload['reports/bundle.json']).hexdigest() in relocated['inputs'].values()
        assert relocated['positiveProcesses']==7 and relocated['negativeProcesses']==1 and not relocated['globalSettingsChanged']
        assert relocated['requestedRates']==['0','1','1.5','2','2.5','3','switch']
        for compiler in ('gcc','msvc'):
            for hz in (12000000,16000000,168000000):
                for mode in ('guard','restore-fail','reentrant'):
                    row,body=log(f'{compiler}-native-cpu-access-{hz}-{mode}')
                    marker=(f'hz={hz} RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0 '
                            f'denied={64 if mode=="restore-fail" else 32} restoreAttempts={2 if mode=="restore-fail" else 1}')
                    assert row['returncode']==0 and marker in body
                    assert 'RCU callbacks drained and thread joined; pending=0' in body
                    if mode=='reentrant':assert re.search(r'reentrant=[1-9][0-9]*',body)
        for suffix in ('simulation/AcceptedAccess.hpp','mcu/lqemu/CheckedCpuSession.hpp','mcu/lqemu/CheckedCpuSession.cpp','mcu/lqemu/CheckedCpuScheduler.cpp'):
            file=next(file for file in main['inputs'] if file.replace('\\','/').endswith('/'+suffix))
            source=payload['source/core/src/'+suffix]
            assert hashlib.sha256(source).hexdigest()==main['inputs'][file]
    if command_input:
        assert campaign['nativeCommandInputProcesses']==18 and campaign['commandInputScenarios']==24
        assert campaign['commandIngressRaces']==400 and campaign['commandPublicationRaces']==200
        for compiler in ('gcc','msvc'):
            row,body=log(compiler+'-command-input')
            assert row['returncode']==0 and 'scenarios=12 ingressRaces=200 publicationRaces=100' in body
            races=re.search(r'accepted=(\d+) rejected=(\d+) futureTimeAccepted=0',body)
            assert races and all(int(value)>0 for value in races.groups()) and sum(map(int,races.groups()))==200
            for hz in (12000000,16000000,168000000):
                for mode in ('queued','direct','restore-fail'):
                    row,body=log(f'{compiler}-native-command-{hz}-{mode}')
                    marker=(f'hz={hz} RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0 acceptedWrites=1 '
                            f'denied={2 if mode=="restore-fail" else 1} restoreAttempts={2 if mode=="restore-fail" else 1}')
                    assert row['returncode']==0 and marker in body and 'RCU callbacks drained and thread joined; pending=0' in body
        for suffix in ('CommandQueue.hpp','SimulationSession.hpp','SimulationSession.cpp'):
            file=next(file for file in main['inputs'] if file.replace('\\','/').endswith('/session/'+suffix))
            assert hashlib.sha256(payload['source/core/src/session/'+suffix]).hexdigest()==main['inputs'][file]
        session,client=(json.loads(payload['reports/'+name+'.json']) for name in ('command-session','command-client'))
        reports.update({'command-session':session,'command-client':client})
        assert session['passed'] and client['passed'] and session['currentCoreObjectGraph'] and client['currentCoreObjectGraph']
        assert session['positiveProcesses']==1 and session['negativeControls']==1 and not session['futureTimeAccepted']
        assert hashlib.sha256(payload['reports/main.json']).hexdigest() in client['inputs'].values()
        assert hashlib.sha256(payload['reports/command-client.json']).hexdigest() in session['inputs'].values()
        for row in session['commands']:
            body=payload[manifest['textArtifacts']['command-session'][row['log']]].decode('utf-8')
            if row['name']=='normal':
                assert row['returncode']==0 and 'Command direct guard: denied=1 restores=1 acceptedWrite=1' in body and 'CommandQueue via SimulationSession: OK' in body
            else:assert row['name']=='omit-command-direct' and row['returncode']==1 and 'FALHOU: command direct guard' in body
        link=next(row for row in client['commands'] if row['name']=='link-omit-command-direct')['command']
        assert any(value.endswith('omit-command-direct.obj') for value in link)
        assert not any(value.endswith('SimulationSession.cpp.obj') for value in link)
    if peripheral:
        assert campaign['preparedInputScenarios']==14
        for compiler in ('gcc','msvc'):
            row,body=log(compiler+'-prepared-inputs')
            assert row['returncode']==0 and 'scenarios=7 preparationBeforeFence=1 failedPreparationReusable=1 refusedMutation=1 failedRestoreClosed=1 nativeCalls=0 futureTimeAccepted=0' in body
        session,client=(json.loads(payload['reports/'+name+'.json']) for name in ('peripheral-session','peripheral-client'))
        reports.update({'peripheral-session':session,'peripheral-client':client})
        assert session['passed'] and client['passed'] and session['currentCoreObjectGraph'] and client['currentCoreObjectGraph']
        assert session['positiveProcesses']==3+4*int(owned) and session['negativeControls']==3+int(memory_input)+3*int(owned) and session['rawMutationCases']==30
        assert session['runtimeEpochs']==1 and session['runtimeProbes']==2 and not session['futureTimeAccepted']
        assert session['nativeRamBytes']==131072 and session['nativeRegisters']==17 and session['exactClock'] and session['modelUnchanged']
        assert session['automaticPublication'] and session['dirtyInputsRefused'] and session['refusalDoesNotLatchFault']
        assert hashlib.sha256(payload['reports/main.json']).hexdigest() in client['inputs'].values()
        assert hashlib.sha256(payload['reports/peripheral-client.json']).hexdigest() in session['inputs'].values()
        expected_names={'raw','native','runtime','omit-peripheral-timer-guard','extend-peripheral-deadline','latch-peripheral-refusal'}
        if memory_input:expected_names.add('publish-untracked-memory-owners')
        if owned:expected_names|={'runtime-owned','runtime-mixed','runtime-file','loader','omit-owned-observation','accept-mixed-memory-ownership','bypass-session-owned-file'}
        assert {row['name'] for row in session['commands']}==expected_names and len(session['commands'])==len(expected_names)
        for row in session['commands']:
            name=row['name'];body=payload[manifest['textArtifacts']['peripheral-session'][row['log']]].decode('utf-8')
            assert row['returncode']==(0 if name in {'raw','native','runtime','runtime-owned','runtime-mixed','runtime-file','loader'} else 1)
            if name=='raw':
                cases=re.findall(r'peripheralCase=([^,]+),denied=1,stateEqual=1',body)
                assert len(cases)==len(set(cases))==30
                assert 'Peripheral raw passed: cases=30 deadlineNs=10000 futureTimeAccepted=0' in body
            elif name=='native':assert 'Peripheral native passed: RAM=128KiB registers=17 exactClock=1 modelEqual=1 restores=1 futureTimeAccepted=0' in body
            elif name=='runtime':
                for dirty in (0,1):assert f'peripheralRuntime={dirty},denied=1,noFaultLatched=1,restores=1,globalWindowClosed=0' in body
                assert 'Peripheral runtime passed: epochs=1 probes=2 automaticPublication=1 dirtyRefused=1 futureTimeAccepted=0' in body
                if memory_input:
                    for covered in (0,1):assert f'memoryControllerCovered={covered},otherOwnersUnknown=1,globalWindowClosed=0' in body
            elif name=='omit-peripheral-timer-guard':assert 'peripheral fixture line' in body and 'denied==1' in body
            elif name=='extend-peripheral-deadline':assert 'checkedPeripheralDeadline(0)==10000' in body
            elif name=='latch-peripheral-refusal':assert 'faultLogged=1' in body
            elif name in ('publish-untracked-memory-owners','accept-mixed-memory-ownership'):assert 'window.inputs.unknown==2+2*dirty' in body
            elif name=='omit-owned-observation':assert 'privateDenied==1' in body
            elif name=='bypass-session-owned-file':assert 'window.inputs.unknown==1+2*dirty' in body
            elif name=='loader':assert re.search(r'Owned loader passed: maps=[1-9][0-9]* aliasesEqual=1 legacyEqual=1 rawViewsExposed=0 nativeCalls=0',body)
            else:
                number={'runtime-owned':1,'runtime-mixed':2,'runtime-file':3}[name];complete=name!='runtime-mixed'
                for dirty in (0,1):
                    unknown=(1 if complete else 2)+2*dirty
                    assert f'ownedMemoryMode={number},dirty={dirty},unknown={unknown},ownershipCovered={int(complete)}' in body
                assert 'Peripheral runtime passed: epochs=1 probes=2 automaticPublication=1 dirtyRefused=1 futureTimeAccepted=0' in body
                if name!='runtime-file':assert 'ownedObservations=privateDenied,foreignDenied,acceptedCopy,retiredCopy,inputIndependent' in body
        variants=['omit-peripheral-timer-guard','extend-peripheral-deadline','latch-peripheral-refusal']
        if memory_input:variants.append('publish-untracked-memory-owners')
        if owned:variants.extend(('omit-owned-observation','accept-mixed-memory-ownership','bypass-session-owned-file'))
        for variant in variants:
            link=next(row for row in client['commands'] if row['name']=='link-'+variant)['command']
            assert any(value.endswith(variant+'.obj') for value in link)
        hal,hal_client=(json.loads(payload['reports/'+name+'.json']) for name in ('peripheral-hal','peripheral-hal-client'))
        reports.update({'peripheral-hal':hal,'peripheral-hal-client':hal_client})
        assert hal['passed'] and hal_client['passed'] and hal['currentCoreObjectGraph'] and hal_client['currentCoreObjectGraph']
        assert hal['functionalProcesses']==28 and hal['baselineTracesEqual'] and hal['peripheralCapabilityForwarded'] and not hal['futureTimeAccepted']
        assert len(hal['cases'])==28 and all(case['baselineTraceEqual'] for case in hal['cases'])
        assert hashlib.sha256(payload['reports/main.json']).hexdigest() in hal['inputs'].values()
        assert hashlib.sha256(payload['reports/main.json']).hexdigest() in hal_client['inputs'].values()
        assert hashlib.sha256(payload['reports/peripheral-hal-client.json']).hexdigest() in hal['inputs'].values()
        forwarded=next(entry for file,entry in manifest['textArtifacts']['peripheral-hal'].items() if file.endswith('CheckedStm32HalIoTrace.hpp'))
        assert b'public CheckedPeripheralAccess' in payload[forwarded]
        assert b'bindCheckedPeripheralAccess(std::move(view),std::move(invalidate))' in payload[forwarded]
        assert len(manifest['baselineHalLogs'])==28
        def hal_trace(data):
            return [line for line in data.decode('utf-8').splitlines() if line.startswith(('ioRam=','ioEdges=','ioWrites=','ioReads=',
                'ioIrqs=','ioClock=','ioInvalidations=','halRam=','halEdges=','halWrites=','halControl=','halClock=','Checked '))]
        assert {case['name'] for case in hal['cases']}=={row['name'] for row in hal['commands'] if row['name']!='build-client'}
        for row in hal['commands']:
            assert row['returncode']==0
            if row['name']=='build-client':continue
            previous=next(file for file in manifest['baselineHalLogs'] if file.replace('\\','/').endswith('/'+row['name']+'.log'))
            entry=manifest['baselineHalLogs'][previous];data=payload[entry]
            assert hashlib.sha256(data).hexdigest()==hal['inputs'][previous]
            current=payload[manifest['textArtifacts']['peripheral-hal'][row['log']]]
            assert hal_trace(data) and hal_trace(current)==hal_trace(data)
        for suffix in ('mcu/CheckedFirmware.hpp','mcu/McuComponent.hpp','mcu/lqemu/CheckedPeripheralAccess.hpp',
                       'mcu/lqemu/CheckedStm32GpioAdapter.cpp','mcu/lqemu/McuComponentChecked.cpp','simulation/Scheduler.hpp','simulation/Scheduler.cpp'):
            file=next(file for file in main['inputs'] if file.replace('\\','/').endswith('/'+suffix))
            assert hashlib.sha256(payload['source/core/src/'+suffix]).hexdigest()==main['inputs'][file]
    if memory_input:
        assert campaign['memoryInputScenarios']==20 and session['memoryControllerInputsPrepared'] and session['otherMemoryOwnersUnknown']
        cmake=next(file for file in main['inputs'] if file.replace('\\','/').endswith('/core/CMakeLists.txt'))
        assert hashlib.sha256(payload['source/core/CMakeLists.txt']).hexdigest()==main['inputs'][cmake]
        assert hal['memoryCapabilityForwarded']
        assert b'setCheckedMemoryAccessGuard(std::move(guard))' in payload[forwarded]
        assert b'checkedMemoryInputReady()' in payload[forwarded]
        for compiler in ('gcc','msvc'):
            row,body=log(compiler+'-memory-inputs')
            assert row['returncode']==0 and 'scenarios=10 pureQueries=2000 aliases=2 foreignRefused=1 pendingWritesRefused=1 unsupportedUnknown=1' in body
        for suffix in ('mcu/lqemu/CheckedMemoryBus.hpp','mcu/lqemu/CheckedMemoryBus.cpp','mcu/lqemu/CheckedMemorySource.hpp'):
            file=next(file for file in main['inputs'] if file.replace('\\','/').endswith('/'+suffix))
            assert hashlib.sha256(payload['source/core/src/'+suffix]).hexdigest()==main['inputs'][file]
    if owned:
        assert campaign['ownedMemoryCopyProcesses']==2 and session['ownedMemoryStorageImplemented']
        assert session['ownedMemoryRuntimeEpochs']==3 and session['ownedMemoryRuntimeProbes']==6
        for flag in ('ownedMemoryMixedRefused','ownedMemoryPrivateReadsRefused','ownedMemoryForeignReadsRefused','ownedFileLoaderAliasesEqual','sessionFileStorageManaged'):
            assert session[flag]
        assert hal['ownedMemoryStorageImplemented'] and hal['guardedRamObservations']
        assert reports['irq-client']['managedStorage']
        assert all(row['managedStorage'] for row in reports['performance']['performance'] if row['variant']=='candidate')
        managed_fixture=next(entry for file,entry in manifest['textArtifacts']['peripheral-hal'].items() if file.endswith('CheckedF411HalDmaTest.cpp'))
        assert b'file.managedMemory=true;' in payload[managed_fixture] and b'owned->read(part,4*i,4)' in payload[managed_fixture]
        for compiler in ('gcc','msvc'):
            row,body=log(compiler+'-owned-storage')
            assert row['returncode']==0 and 'Owned memory copy passed: independentInput=1 independentOutput=1 ranges=1 permissions=1 coldForeignRead=1 rawViewsExposed=0' in body
        for suffix in ('mcu/CheckedMemoryStorage.hpp','mcu/CheckedFirmwareLoader.hpp','mcu/lqemu/CheckedFirmwareLoader.cpp','mcu/lqemu/SessionChecked.cpp'):
            file=next(file for file in main['inputs'] if file.replace('\\','/').endswith('/'+suffix))
            assert hashlib.sha256(payload['source/core/src/'+suffix]).hexdigest()==main['inputs'][file]
        avr,avr_reference=(json.loads(payload['reports/'+name+'.json']) for name in ('avr-editor','avr-reference'))
        reports.update({'avr-editor':avr,'avr-reference':avr_reference})
        assert avr['passed'] and avr_reference['passed'] and avr['productionMain'] and not avr['smoke']
        assert avr['epochs']==len(avr['histories'])==32 and avr['positiveProcesses']==16 and avr['negativeProcesses']==2
        assert avr['productionHistoryFlow'] and avr['captureContinuesPastNativeRing'] and not avr['ramInjected'] and not avr['sdkPatched']
        assert hashlib.sha256(payload['reports/main.json']).hexdigest() in avr['protected'].values()
        canonical=lambda histories:[{key:value for key,value in row.items() if key!='generation'} for row in histories]
        assert canonical(avr['histories'])==canonical(avr_reference['histories'])
        assert {row['model'] for row in avr['histories']}=={'atmega328p','atmega32u4'}
        for row in avr['histories']:assert row['rows']==1251 and len(row['transitions'])==6
        assert len(avr['commands'])==18
        for row in avr['commands']:
            assert row['returncode']==(1 if row['expectedFailure'] else 0)
            entry=next(entry for file,entry in manifest['textArtifacts']['avr-editor'].items()
                       if file.replace('\\','/').endswith('/'+row['log'].replace('\\','/')) or file==row['log'])
            assert hashlib.sha256(payload[entry]).hexdigest()==row['logSha256']
            body=payload[entry].decode('utf-8')
            if row['expectedFailure']:assert 'AVR CLOCK EDITOR passed=1' not in body
            else:assert 'AVR CLOCK EDITOR passed=1' in body and 'SDK=original RAM-injection=none shutdown=clean' in body
    assert main['productionMain'] and main['compilerJobs'] == 1
    header = next(file for file in main['inputs'] if file.replace('\\', '/').endswith('/simulation/InputDomain.hpp'))
    assert hashlib.sha256(payload['source/core/src/simulation/InputDomain.hpp']).hexdigest() == main['inputs'][header]
    assert editor['core'] == main['core'] and editor['productionMain'] and editor['baselineHistoriesEqual']
    assert hashlib.sha256(payload['reports/main.json']).hexdigest() in editor['inputs'].values()
    assert editor['epochs'] == 28 and editor['positiveProcesses'] == 7 and editor['negativeProcesses'] == 1
    assert editor['requestedRates'] == ['0', '1', '1.5', '2', '2.5', '3', 'switch']
    assert editor['sdkPathRemoved'] and not editor['globalSettingsChanged']
    assert ctest['tests'] == (6 if peripheral else 5 if command_input else 4 if borrowed else 2) and ctest['mainArtifactsUnchanged']
    for name, report in reports.items():
        for file, entry in manifest['textArtifacts'][name].items():
            assert hashlib.sha256(payload[entry]).hexdigest() == report['artifacts'][file]
    if borrowed:
        dma, client, reference = (reports[name] for name in ('dma','dma-client','dma-reference'))
        assert dma['currentCoreObjectGraph'] and dma['baselineDmaTracesEqual'] and dma['privatePreflightRejected']
        assert dma['functionalProcesses']==182 and dma['negativeControls']==1 and len(dma['cases'])==182
        assert hashlib.sha256(payload['reports/main.json']).hexdigest() in client['inputs'].values()
        assert hashlib.sha256(payload['reports/dma-reference.json']).hexdigest() in dma['inputs'].values()
        assert hashlib.sha256(payload['reports/dma-client.json']).hexdigest() in dma['inputs'].values()
        previous=[row for row in reference['runs'] if row['kind']=='dma']
        assert len(previous)==182
        for case, old in zip(dma['cases'],previous):
            index=case['index'];assert case==dma['cases'][index]
            row=dma['commands'][index];assert row['name']=='dma-'+str(index) and row['returncode']==0
            body=payload[manifest['textArtifacts']['dma'][row['log']]].decode('utf-8').replace('\r\n','\n')
            trace=lambda value:dict(re.findall(r'^(dma(?:Ram|Data|Programs|Clocks|Irqs))=(.*)$',value.replace('\r\n','\n'),re.M))
            assert trace(body)==case['traces']==trace(old['output'])
            assert 'dmaCold=clockRollback,gate,resume,reset,noLateWrite' in body and 'leases=retired' in body
            for key in ('clock','rate','origin','mode'):assert case[key]==old[key]
        control=dma['commands'][-1];assert control['name']=='negative-preflight' and control['returncode']==1
        assert 'dmaCold=' not in payload[manifest['textArtifacts']['dma'][control['log']]].decode('utf-8')
        performance=reports['performance'];measurements=performance['performance']
        assert performance['comparisonAxis']=='core' and performance['mmioEqual'] and performance['ramEqual']
        assert not performance['admissionEnabled'] and not performance['grantsChanged'] and not performance['compilerJobs']
        assert hashlib.sha256(payload['reports/irq-reference.json']).hexdigest() in performance['inputs'].values()
        assert hashlib.sha256(payload['reports/irq-client.json']).hexdigest() in performance['inputs'].values()
        assert hashlib.sha256(payload['reports/main.json']).hexdigest() in reports['irq-client']['inputs'].values()
        assert len(measurements)==56
        commands={row['name']:row for row in performance['commands']}
        streams=[];states=[];providers=[]
        for variant in ('reference','candidate'):
            for backend in ('exclusive','service'):
                row=commands[f'trace-{variant}-{backend}'];assert not row['returncode']
                body=payload['data/'+row['logSha256']+'.log'].decode('utf-8')
                streams.append([line for line in body.splitlines() if line.startswith('irqMmio=')])
                states.append(json.loads(payload[manifest['textArtifacts']['performance'][row['command'][-1]]]))
                providers.append(performance['protected'][row['command'][1]])
        assert len(set(providers))==1 and len(streams[0])==20006
        assert all(stream==streams[0] for stream in streams) and all(state==states[0] for state in states)
        assert states[0]['ramBytes']==131072
        assert len(states[0]['warmRamHex'])==len(states[0]['endRamHex'])==2*states[0]['ramBytes']
        seen=set()
        for sample in measurements:
            key=(sample['pair'],sample['backendName'],sample['variant']);assert key not in seen;seen.add(key)
            row=commands[f'perf-{key[0]}-{key[1]}-{key[2]}'];assert not row['returncode']
            body=payload['data/'+row['logSha256']+'.log']
            result=json.loads(next(line.split(b'=',1)[1] for line in body.splitlines() if line.startswith(b'checkedIrqBench=')))
            assert all(sample[key]==value for key,value in result.items())
            assert result['passed'] and result['interrupts']==10000 and not result['profileEnabled'] and not result['stateSnapshot']
        for backend in ('exclusive','service'):
            ratios=[next(row['achievedFactor'] for row in measurements if row['pair']==pair and row['backendName']==backend and row['variant']=='candidate')/
                    next(row['achievedFactor'] for row in measurements if row['pair']==pair and row['backendName']==backend and row['variant']=='reference') for pair in range(14)]
            stats=performance['statistics'][backend]
            assert stats['pairedRatios']==ratios and stats['medianPairedRatio']==statistics.median(ratios)
            assert stats['fasterPairs']==sum(ratio>1 for ratio in ratios)
    assert not manifest['futureTimeAccepted'] and not manifest['fullAuditComplete']
    return dict(passed=True, functionalProcesses=functional, negativeControls=negative,
                nativeInputDomainProcesses=30, nativeBorrowedMemoryProcesses=30 if borrowed else 0,
                nativeCpuAccessProcesses=18 if cpu else 0,
                nativeCommandInputProcesses=18 if command_input else 0,commandIngressRaces=400 if command_input else 0,
                commandPublicationRaces=200 if command_input else 0,commandSessionProcesses=1 if command_input else 0,
                preparedInputScenarios=14 if peripheral else 0,peripheralRawCases=30 if peripheral else 0,
                peripheralRuntimeEpochs=1 if peripheral else 0,peripheralRuntimeProbes=2 if peripheral else 0,
                peripheralNegativeControls=3+int(memory_input)+3*int(owned) if peripheral else 0,
                ownedMemoryCopyProcesses=2 if owned else 0,ownedMemoryRuntimeEpochs=3 if owned else 0,
                ownedMemoryRuntimeProbes=6 if owned else 0,
                ownedAvrEditorEpochs=32 if owned else 0,
                memoryInputScenarios=20 if memory_input else 0,
                peripheralHalProcesses=28 if peripheral else 0,
                dmaProcesses=182 if borrowed else 0, performanceWindows=56 if borrowed else 0,
                editorEpochs=56 if cpu else 28, ctestTests=ctest['tests'], futureTimeAccepted=False)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    print(json.dumps(verify(parser.parse_args().directory)))
