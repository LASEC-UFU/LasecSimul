"""Reuse the journal differential suite against an opaque native CPU frame.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('test_checkpoint_journal.py');code=base.read_text(encoding='utf-8')
    old="('clients','native','base','descriptor','output')";assert code.count(old)==1
    code=code.replace(old,"('clients','native','base','descriptor','output','journal-controls')")
    old="    env={k:v for k,v in os.environ.items()";assert code.count(old)==1
    code=code.replace(old,"""    controls=json.loads(args.journal_controls.read_text());assert controls['passed']
    for name in ('skip-store','skip-fill','skip-arm','skip-helper'):
        verify(json.loads((args.journal_controls.parent/name/'report.json').read_text()))
        providers[name]=controls['providers'][name];inputs[providers[name]]=sha(providers[name])
    inputs[str(args.journal_controls.resolve())]=sha(args.journal_controls)
"""+old)
    old="expected=expected,log=str(log)";assert code.count(old)==1
    code=code.replace(old,"expected=(r.returncode if expected=='nonzero' else expected),log=str(log)")
    old="assert r.returncode==expected,(name,body[-3000:])";assert code.count(old)==1
    code=code.replace(old,"assert (r.returncode!=0 if expected=='nonzero' else r.returncode==expected),(name,body[-3000:])")
    old="        for kind in ('warm','cold','overlap','cross','unaligned-host','victim','helper-tail'):";assert code.count(old)==1
    code=code.replace(old,"""        assert 'frame' in clients['binaries']
        for kind in ('fpu','system','fault','lockup'):
            prefix='frame-'+str(hz)+'-'+kind
            expected=record(prefix+'-reference','frame','reference',[hz,kind,'baseline'],'frameState=')
            for provider in ('fast','diagnostic'):
                name=prefix+'-'+provider
                assert record(name,'frame',provider,[hz,kind,'candidate'],'frameState=')==expected,name
                if provider=='diagnostic':
                    body=(out/(name+'.log')).read_text()
                    assert 'compactFrame=restore-equal' in body and 'compactFrameSynthetic=32-opaque-cpu-and-mpu,live-unchanged' in body
"""+old)
    old='    # No compilation, diagnostics or profiler runs during paired timing.';assert code.count(old)==1
    code=code.replace(old,"""    name='negative-compact-r7';ram=out/(name+'.ram')
    body=run(name,'api','corrupt',[16000000,'abort',ram],'nonzero')
    assert 'Compact frame differs from numeric restore oracle' in body
    negative.append(dict(name=name,detected=True,marker='Compact frame differs from numeric restore oracle'))
    name='negative-compact-fpu';ram=out/(name+'.ram')
    body=run(name,'frame','skip-fpu',[16000000,'fpu','candidate',ram],'nonzero')
    assert 'frameSections(cpu)==originalSections' in body
    negative.append(dict(name=name,detected=True,marker='frameSections(cpu)==originalSections'))
    name='negative-compact-mpu';ram=out/(name+'.ram')
    body=run(name,'api','skip-mpu',[16000000,'abort',ram],'nonzero')
    assert 'Compact frame synthetic deep MPU restore differs' in body
    negative.append(dict(name=name,detected=True,marker='Compact frame synthetic deep MPU restore differs'))
"""+old)
    code=code.replace('diagnosticFullRamOracle=True','diagnosticFullRamOracle=False,diagnosticNumericCpuControllerOracle=True')
    code=code.replace("'checkpointJournal='","'compactFrame=restore-equal'")
    old="Path(__file__).with_name('run_checkpoint_cost.py'))}";assert code.count(old)==1
    code=code.replace(old,"Path(__file__).with_name('run_checkpoint_cost.py'),BASE)}")
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
