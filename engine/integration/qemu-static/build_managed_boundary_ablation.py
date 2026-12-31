"""Same private helpers/full snapshots, without the wake-boundary planner.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import build_managed_boundary_probe as boundary
import build_irq_frontier_experiment as frontier


def driver(body):
    body=boundary.driver(body)
    old='        if(!m_epoch && planReadOnlyPrefix(now,m_scheduler.nextEventSnapshotNs(),true))return;'
    assert body.count(old)==1
    return body.replace(old,'        /* ablation: ordinary completion planning only */')


def extra(code):
    code=boundary.extra(code)
    old='    env=vc_environment();commands=[];artifacts.update({})';assert code.count(old)==1
    code=code.replace(old,"    builder=Path(__file__).with_name('build_managed_boundary_ablation.py');inputs[str(builder.resolve())]=sha(builder)\n"+old)
    return code.replace('instructionBoundaryProbe=True,','instructionBoundaryProbe=True,wakePlannerDisabled=True,')


if __name__=='__main__':frontier.main(extra=extra,component_impl=boundary.failure.managed.component,scheduler_impl=driver)
