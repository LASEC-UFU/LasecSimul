"""Add frame mode selection/counters to the real-model persistent client.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from build_persistent_owner import transform as owner_transform
from prepare_compact_frame import replace


def transform(body):
    body='#include "stack_frame_api.h"\n'+owner_transform(body)
    body=replace(body,'    const LqPersistentOwnerApi* m_ownerApi=nullptr;',
        '    const LqStackFrameApi* m_frame=nullptr;\n    LqStackFrameStats m_frameStats{};\n    uint32_t m_frameMode=3;\n    const LqPersistentOwnerApi* m_ownerApi=nullptr;')
    needle='        CHECK(lq_test_persistent_cpu);'
    body=replace(body,needle,needle+'''
        if(auto value=std::getenv("LQEMU_TEST_STACK_FRAME_MODE"))m_frameMode=std::stoul(value);
        CHECK(m_frameMode<=15);
        auto frameLookup=reinterpret_cast<LqStackFrameLookup>(GetProcAddress(module,"lq_test_stack_frame_api"));
        if(frameLookup){CHECK(!frameLookup(0));m_frame=frameLookup(1);CHECK(m_frame && m_frame->struct_size==sizeof(*m_frame) && m_frame->version==1 && m_frame->control);
            CHECK(!m_frame->control(lq_test_persistent_cpu,m_frameMode,&m_frameStats));}
        else CHECK(m_frameMode==0);''')
    body=replace(body,'    bool persistentEnabled() const {', '''    void captureFrameStats(){if(m_frame)CHECK(!m_frame->control(lq_test_persistent_cpu,UINT32_MAX,&m_frameStats));}
    uint32_t frameMode() const {return m_frameMode;}
    nlohmann::json frameStats() const {return {{"attempts",m_frameStats.attempts},{"pushes",m_frameStats.pushes},{"pops",m_frameStats.pops},
        {"permissionQueries",m_frameStats.permissionQueries},{"ramWords",m_frameStats.ramWords},{"fallbacks",m_frameStats.fallbacks}};}
    bool persistentEnabled() const {''')
    body=replace(body,'domain.controls();domain.close();','domain.captureFrameStats();domain.controls();domain.close();')
    body=replace(body,'{"persistentOwnerEnabled",domain.persistentEnabled()}',
        '{"stackFrameMode",domain.frameMode()},{"stackFrame",domain.frameStats()},{"persistentOwnerEnabled",domain.persistentEnabled()}')
    return body


if __name__=='__main__':
    base=Path(__file__).with_name('build_persistent_owner.py');code=base.read_text()
    code=replace(code,'def transform(body):','def original_owner_transform(body):')
    code=replace(code,"for name in ('persistent_owner_api.h','build_owned_mmio.py','owned_mmio_api.h'):",
        "for name in ('persistent_owner_api.h','build_owned_mmio.py','owned_mmio_api.h','build_persistent_owner.py','stack_frame_api.h'):")
    code=replace(code,'persistentOwnerExperiment=True,','persistentOwnerExperiment=True,stackFrameExperiment=True,')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,transform=transform))
