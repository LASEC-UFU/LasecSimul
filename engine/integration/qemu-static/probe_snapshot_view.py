"""Prepare shared-view decoders with unchanged public decoder entry guards.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import subprocess
import sys
from native_packet_sdk import sha,save
from profile_native_irq import replace
from test_context_retirement import verify
from test_service_api import ROOT

CHECKER=r'''
int lq_tcg_arm_snapshot_state(LqTcgArmRunner *runner,const void *buf,size_t size,LqTcgArmSnapshotState *out)
{
    if(!out)return snapshot_view_candidate(runner,buf,size,out);
    uintptr_t input=(uintptr_t)buf,output=(uintptr_t)out;
    if((output>=input && output-input<size) || (input>=output && input-output<sizeof(*out))){
        int a=snapshot_view_reference(runner,buf,size,out),b=snapshot_view_candidate(runner,buf,size,out);
        if(a==b)return b;
        fprintf(stderr,"snapshot view reference mismatch overlap=%d/%d\n",a,b);return -EPROTO;
    }
    LqTcgArmSnapshotState *expected=g_new0(LqTcgArmSnapshotState,1);
    int a=snapshot_view_reference(runner,buf,size,expected),b=snapshot_view_candidate(runner,buf,size,out);
    bool equal=a==b && (b || !memcmp(expected,out,sizeof(*out)));g_free(expected);
    if(!equal){fprintf(stderr,"snapshot view reference mismatch status=%d/%d\n",a,b);return -EPROTO;}
    static __thread bool announced;
    if(!b && !announced){announced=true;fprintf(stderr,"snapshotViewCompared=1\n");}
    return b;
}
'''


def transform(text,kind,header):
    public='lq_tcg_arm_snapshot_'+kind
    start=text.index('int '+public+'(')
    function=text[start:]
    anchor='    ARMCPU *live = system->cpu;' if kind=='cpu' else '    LqTcgControllerSnapshot state = {'
    split=function.index(anchor)
    body=function[split:].replace('view.','view->').replace('&view,','view,')
    result_type='LqTcgArmCpuSnapshot' if kind=='cpu' else 'LqTcgControllerSnapshot'
    helper=('int '+public+'_view(ARMv7MState *system,const LqTcgArmSnapshotView *view,'+result_type+' *out)\n{\n'
            '    int status=0;\n'+body)
    wrapper=function[:split]+'    return '+public+'_view(system,&view,out);\n}\n'
    return replace(text[:start]+helper+'\n'+wrapper,'#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "'+header.as_posix()+'"')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('native','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();native=json.loads(args.native.read_text());verify(native)
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    names=('arm_snapshot_cpu.c','arm_snapshot_controllers.c','arm_snapshot_state.c')
    originals={name:next(Path(file) for file in native['sourceHashes'] if Path(file).name==name) for name in names}
    files={};inputs={str(args.native.resolve()):sha(args.native),str(Path(__file__).resolve()):sha(__file__)}
    def write(file,text):file.write_bytes(text.encode());files[str(file)]=sha(file)
    header=out/'view-internal.h'
    write(header,'#include "arm_snapshot_internal.h"\n#include "arm_snapshot_cpu.h"\n#include "arm_snapshot_controllers.h"\n'
        '/* Private only: immutable envelope and live context already validated on the owner under BQL. */\n'
        'int lq_tcg_arm_snapshot_cpu_view(ARMv7MState*,const LqTcgArmSnapshotView*,LqTcgArmCpuSnapshot*);\n'
        'int lq_tcg_arm_snapshot_controllers_view(ARMv7MState*,const LqTcgArmSnapshotView*,LqTcgControllerSnapshot*);\n')
    current={}
    for name,original in originals.items():
        own=ROOT/'engine/cpu/tcg'/name;assert sha(own)==native['sourceHashes'][str(original)]
        inputs[str(own)]=sha(own);text=original.read_text(encoding='utf-8')
        if name!='arm_snapshot_state.c':
            current[name]=transform(text,'cpu' if name.endswith('_cpu.c') else 'controllers',header)
        else:
            current[name]=replace(replace(replace(text,
                'lq_tcg_arm_snapshot_cpu(runner, buf, size, &candidate->cpu)',
                'lq_tcg_arm_snapshot_cpu_view(system, &view, &candidate->cpu)'),
                'lq_tcg_arm_snapshot_controllers(runner, buf, size, &candidate->controllers)',
                'lq_tcg_arm_snapshot_controllers_view(system, &view, &candidate->controllers)'),
                '#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "'+header.as_posix()+'"')
    original_state=originals['arm_snapshot_state.c'].read_text(encoding='utf-8')
    reference=replace(original_state[original_state.index('int lq_tcg_arm_snapshot_state('):],
        'int lq_tcg_arm_snapshot_state(','static int snapshot_view_reference(')
    candidate_state=replace(current['arm_snapshot_state.c'],'int lq_tcg_arm_snapshot_state(',
        'static int snapshot_view_candidate(')
    diagnostic=candidate_state+'\n'+reference+'\n'+CHECKER
    corrupt=replace(candidate_state,'candidate->pending_service = service(candidate->cpu.exception_index);',
        'candidate->pending_service = service(candidate->cpu.exception_index)^1u;')+'\n'+reference+'\n'+CHECKER
    variants={}
    for variant in ('fast','diagnostic','corrupt'):
        folder=out/variant;folder.mkdir();variants[variant]=[]
        for name,body in current.items():
            if name=='arm_snapshot_state.c' and variant!='fast':body=diagnostic if variant=='diagnostic' else corrupt
            source=folder/name;write(source,body);variants[variant].append(dict(original=str(originals[name]),source=str(source)))
    plan=out/'plan.json';save(plan,dict(files=files,variants=variants,diagnosticMarker='snapshot view reference mismatch'))
    save(out/'preparation.json',dict(passed=True,inputs=inputs,generated=files,planSha256=sha(plan)))
    command=[sys.executable,'-B',str(Path(__file__).with_name('build_private_native.py')),'--native',str(args.native.resolve()),'--plan',str(plan),'--output',str(out/'native')]
    subprocess.run(command,check=True)


if __name__=='__main__':main()
