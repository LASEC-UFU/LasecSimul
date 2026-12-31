"""Compose the managed pilot with owner-affine handled recovery failures.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import build_irq_managed_live as managed
import build_irq_frontier_experiment as frontier


def driver(body):
    body=managed.driver(body)
    if managed.BASELINE:return body
    old='''        arm(std::max(at,edgeNs(1)));
    });
}
int CheckedCpuScheduler::runRetained('''
    assert body.count(old)==1
    body=body.replace(old,'''        arm(std::max(at,edgeNs(1)));
    },[this](std::exception_ptr error){
        // Scheduler paused before this owner-affine handoff. Never execute
        // the rejected input, or retry a popped event on an invalid prefix.
        fail(-ECANCELED,error);m_predictedUnits=0;
        try{complete();}catch(...){m_liveAccounting=false;std::fprintf(stderr,"managedFailureCleanup=failed\\n");}
    });
}
int CheckedCpuScheduler::runRetained(''')
    return body


def extra(code):
    code=managed.extra(code)
    old='    env=vc_environment();commands=[];artifacts.update({})'
    assert code.count(old)==1
    code=code.replace(old,"    builder=Path(__file__).with_name('build_irq_managed_failure.py');inputs[str(builder.resolve())]=sha(builder)\n"+old)
    return code.replace('managedLiveFixture=True,','managedLiveFixture=True,handledRecoveryFailure=True,')


if __name__=='__main__':frontier.main(extra=extra,component_impl=managed.component,scheduler_impl=driver)
