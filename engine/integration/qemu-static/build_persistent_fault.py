"""Run the genuine BusFault corpus through the bounded owner entry.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from prepare_compact_frame import replace


def transform(body):
    body='#include "persistent_owner_api.h"\n#include <exception>\n'+body
    body=replace(body,'int wmain(int argc,wchar_t** argv){try{','extern "C" { thread_local LqCpu *lq_test_persistent_cpu=nullptr; }\nint wmain(int argc,wchar_t** argv){try{')
    body=replace(body,'    uint64_t cycles=0,instructions=0;bool slept=false;', '''    auto module=GetModuleHandleW(argv[1]);CHECK(module);
    auto lookup=reinterpret_cast<LqPersistentOwnerLookup>(GetProcAddress(module,"lq_test_persistent_owner_api"));CHECK(lookup);
    const auto* owner=lookup(1);CHECK(owner && owner->version==1 && owner->struct_size==sizeof(*owner));
    uint64_t cycles=0,instructions=0;bool slept=false;
    auto execute=[&](){''')
    body=replace(body,'cpu.run(quantum,run)','owner->run_current(quantum,&run)')
    body=replace(body,'    }CHECK(slept);','''    }CHECK(slept);
    };
    std::exception_ptr failure;struct Work {decltype(execute)* call;std::exception_ptr* error;} work{&execute,&failure};
    uint64_t used=0;const int status=owner->enter(lq_test_persistent_cpu,1024,1,[](void* opaque) noexcept {
        auto& work=*static_cast<Work*>(opaque);try{(*work.call)();return 0;}
        catch(...){*work.error=std::current_exception();return -ECANCELED;}
    },&work,&used);
    if(failure)std::rethrow_exception(failure);CHECK(!status && used);''')
    return body


if __name__=='__main__':
    base=Path(__file__).with_name('build_current_irq_benchmark.py');code=base.read_text()
    code=replace(code,"for name in ('core','output'):","for name in ('core','output','owner-build','fault-build'):")
    needle='    env=vc_environment();commands=[];artifacts={}'
    code=replace(code,needle,needle+'''
    owner=json.loads(a.owner_build.read_text());fault=json.loads(a.fault_build.read_text());assert owner['passed'] and fault['passed']
    for report in (owner,fault):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report[group].items():assert sha(file)==digest,file;protected[file]=digest
    for file in (a.owner_build,a.fault_build):inputs[str(file.resolve())]=sha(file)
    privateSession=next(Path(file) for file in owner['artifacts'] if file.endswith('persistent-session.obj'))
    firmware=fault['firmware']
''')
    start=code.index("    bench=compile('benchmark'");end=code.index('    profiled=[]',start)
    code=code[:start]+"    source=ROOT/'engine/tests/core_checked_owner_fault.cpp'\n    bench=compile('fault',source,transform(source.read_text()))\n"+code[end:]
    code=replace(code,"template=original if body is not None else ROOT/'core/src/main.cpp'","template=ROOT/'core/src/main.cpp'")
    code=replace(code,"['/showIncludes','/I'+str(ROOT/'core/src/mcu/lqemu')]","['/showIncludes','/I'+str(ROOT/'core/src/mcu/lqemu'),'/I'+str(ROOT/'engine/integration/qemu-static')]")
    code=replace(code,"variants=[('benchmark',[]),('traced',[trace])]","variants=[('fault',[privateSession])]")
    code=replace(code,"        cmd += [str(bench),*map(str,extra),'/MAP:'+str(mapfile)];run('link-'+name,cmd)",
        "        cmd=[v for v in cmd if not v.endswith('CheckedCpuSession.cpp.obj')]\n        cmd += [str(bench),*map(str,extra),'/MAP:'+str(mapfile)];run('link-'+name,cmd)")
    code=replace(code,'privateTraceUnits=1,','persistentOwnerFaultExperiment=True,firmware=firmware,privateSessionUnitsReused=1,privateTraceUnits=0,')
    code=replace(code,'inputs={str(f.resolve()):sha(f) for f in (a.core,Path(__file__),','inputs={str(f.resolve()):sha(f) for f in (a.core,BASE,Path(__file__),')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base,transform=transform))
