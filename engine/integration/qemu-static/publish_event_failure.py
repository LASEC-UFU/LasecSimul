"""Verify and archive optional handled pre-event failures in the current Core.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('publish_managed_live.py');code=base.read_text()
    old="(('candidate','candidate-v3'),('baseline','baseline-v2'),('campaign','campaign-v2'),('control','control-v1'),('late','late-v3'))"
    assert code.count(old)==1
    code=code.replace(old,"(('candidate','candidate-v2'),('baseline','baseline-v2'),('campaign','campaign-v1'),('control','control-v1'),('late','late-v1'),('unit','gcc-v2'),('ctest','ctest-v3'))")
    old="    candidate=reports['candidate'];campaign=reports['campaign'];late=reports['late']"
    assert code.count(old)==1
    code=code.replace(old,old+'''
    assert candidate['handledRecoveryFailure'] and late['handledRecoveryFailure'] and late['cleanNativeShutdownOnFailure']
    assert late['negativeControls'][0]['cleanNativeShutdown'] and late['negativeControls'][0]['exceptionDeliveredToRuntime'] and late['negativeControls'][0]['returncode']==1
    assert reports['unit']['scenarios']==6 and reports['unit']['negativeControls']==1
    assert reports['ctest']['tests']==7 and reports['ctest']['mainArtifactsUnchanged']
''')
    code=code.replace('privateManagedCheckedRuntime=True,','privateManagedCheckedRuntime=True,optionalHandledFailure=True,pausesBeforeFailureHandler=True,failedInputActionPrevented=True,cleanNativeShutdownOnFailure=True,gccScenarios=6,gccNegativeControls=1,productionCTests=7,')
    old="        add(z,'main/report.json',a.main);add(z,'native/report.json',a.native)";assert code.count(old)==1
    code=code.replace(old,old+'''
        for row in main['commands']:
            file=a.main.parent/row['log'];assert sha(file)==row['logSha256'] and row['returncode']==0
            add(z,'main/logs/'+file.name,file)
''')
    code=code.replace("root/'campaign-v2'","root/'campaign-v1'").replace("root/'late-v3'","root/'late-v1'")
    old="        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):"
    assert code.count(old)==1
    code=code.replace(old,'''        for name in ('build_irq_managed_failure.py','test_managed_failure.py','test_scheduler_before_event.py','test_scheduler_commit_main.py','publish_managed_live.py','publish_event_failure.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for name in ('core/src/simulation/Scheduler.hpp','core/src/simulation/Scheduler.cpp','core/test/core/simulation/SchedulerBeforeEventTest.cpp'):
            add(z,'current/'+name,ROOT/name)
        add(z,'earlier/original-exception-identity-test.cpp',root/'main-v1/source/core/test/core/simulation/SchedulerBeforeEventTest.cpp')
'''+old)
    # The base publisher already includes its own current tool once.
    code=code.replace("'publish_managed_live.py','publish_event_failure.py'","'publish_event_failure.py'")
    old="for folder in ('candidate-v1','candidate-v2','baseline-v1','campaign-v1','late-v1','late-v2'):"
    assert code.count(old)==1;code=code.replace(old,"for folder in ('gcc-v1','ctest-v1','candidate-v1','baseline-v1','main-v1'):")
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__))
