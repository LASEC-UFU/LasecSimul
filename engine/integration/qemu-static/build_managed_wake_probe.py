"""Private wake-boundary forecast experiment, optionally instrumented.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import sys
import build_irq_managed_failure as failure
import build_managed_hot_profile as profile
import build_irq_frontier_experiment as frontier

PROFILE='--profile' in sys.argv
if PROFILE:sys.argv.remove('--profile')


def driver(body):
    body=profile.driver(body) if PROFILE else failure.driver(body)
    old='edgeNs(0)==now && horizon>now';assert body.count(old)==1
    body=body.replace(old,'edgeNs(0)<=now && horizon>now')
    old='''        sleeping(false);
        m_wakeJoin=static_cast<bool>(m_epoch);''';assert body.count(old)==1
    return body.replace(old,old+'''
        if(!m_epoch && planReadOnlyPrefix(now,m_scheduler.nextEventSnapshotNs()))return;''')


def extra(code):
    code=profile.extra(code) if PROFILE else failure.extra(code)
    old='    env=vc_environment();commands=[];artifacts.update({})';assert code.count(old)==1
    code=code.replace(old,"    builder=Path(__file__).with_name('build_managed_wake_probe.py');inputs[str(builder.resolve())]=sha(builder)\n"+old)
    return code.replace('handledRecoveryFailure=True,','handledRecoveryFailure=True,wakeBoundaryForecast=True,')


if __name__=='__main__':frontier.main(extra=extra,component_impl=profile.component if PROFILE else failure.managed.component,scheduler_impl=driver)
