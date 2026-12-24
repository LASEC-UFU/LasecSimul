"""Sample nested native IRQ phases in private DLLs; preserve the accepted build.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shlex
import statistics
import subprocess

from test_service_api import ROOT, save, sha
from test_context_retirement import verify

HEADER = r'''
#ifndef LQ_NATIVE_PROFILE_H
#define LQ_NATIVE_PROFILE_H
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
typedef struct { uint64_t calls, samples, ticks; } LqNativeSlot;
typedef struct { LqNativeSlot *slot; int64_t start; bool sampled; } LqNativeScope;
extern __thread LqNativeSlot lq_native_slots[12];
extern __thread int64_t lq_native_frequency;
static inline LqNativeScope lq_native_begin(unsigned index) {
    LqNativeSlot *slot = &lq_native_slots[index];
    LqNativeScope scope = {.slot=slot, .sampled=(++slot->calls % LQ_NATIVE_STRIDE)==1};
    if (scope.sampled) {
        LARGE_INTEGER value;
        if (!lq_native_frequency) {
            BOOL ok=QueryPerformanceFrequency(&value); g_assert(ok); lq_native_frequency=value.QuadPart;
        }
        BOOL ok=QueryPerformanceCounter(&value); g_assert(ok); scope.start=value.QuadPart;
    }
    return scope;
}
static inline void lq_native_end(LqNativeScope scope) {
    if (scope.sampled) {
        LARGE_INTEGER value; BOOL ok=QueryPerformanceCounter(&value); g_assert(ok);
        scope.slot->ticks+=(uint64_t)(value.QuadPart-scope.start); ++scope.slot->samples;
    }
}
static inline void lq_native_dump(size_t call_size) {
    static const char *const names[]={"syncPre","instanceRun","syncPost","engineRun",
        "cycles","publish","timers","syncEntry","runPrepared","hostRun","completion","tcgExecute"};
    fprintf(stderr,"nativeIrqProfile={\"stride\":%u,\"frequency\":%lld,\"callSize\":%llu,\"phases\":{",
        LQ_NATIVE_STRIDE,(long long)lq_native_frequency,(unsigned long long)call_size);
    for (unsigned i=0;i<12;++i) {
        LqNativeSlot s=lq_native_slots[i];
        fprintf(stderr,"%s\"%s\":{\"calls\":%llu,\"samples\":%llu,\"sampleTicks\":%llu}",
            i?",":"",names[i],(unsigned long long)s.calls,(unsigned long long)s.samples,(unsigned long long)s.ticks);
    }
    fprintf(stderr,"}}\n");
}
#endif
'''


def replace(text, anchor, value):
    assert text.count(anchor) == 1, anchor
    return text.replace(anchor, value)


def instrument(name, text):
    text = '#include "native-phase.h"\n' + text
    if name == 'arm_engine.c':
        text = replace(text, 'struct LqCpu {', '__thread LqNativeSlot lq_native_slots[12];\n__thread int64_t lq_native_frequency;\nstruct LqCpu {')
        text = replace(text, 'int status=lq_tcg_arm_instance_native_sync(in);if(status)return status;\n        LqTcgArmRunResult answer;',
                       'LqNativeScope pre=lq_native_begin(0);\n        int status=lq_tcg_arm_instance_native_sync(in);lq_native_end(pre);if(status)return status;\n        LqTcgArmRunResult answer;')
        text = replace(text, 'status=lq_tcg_arm_instance_run(in,c->value,tcg_cpu_exec,&answer);',
                       'LqNativeScope execute=lq_native_begin(1);\n        status=lq_tcg_arm_instance_run(in,c->value,tcg_cpu_exec,&answer);lq_native_end(execute);')
        text = replace(text, 'c->run=(LqCpuCheckedRun){.result=answer.result,.has_stop=answer.has_stop,',
                       'LqNativeScope post=lq_native_begin(2);\n        const int time_status=lq_tcg_arm_instance_native_sync(in);lq_native_end(post);\n        c->run=(LqCpuCheckedRun){.result=answer.result,.has_stop=answer.has_stop,')
        text = replace(text, '.time_status=lq_tcg_arm_instance_native_sync(in)};', '.time_status=time_status};')
        text = replace(text, 'Call c={.op=RUN,.value=budget};int status=invoke(cpu,&c);',
                       'LqNativeScope scope=lq_native_begin(3);\n    Call c={.op=RUN,.value=budget};int status=invoke(cpu,&c);lq_native_end(scope);')
        text = replace(text, '{Call c={.op=CYCLES,.counter=out};return invoke(cpu,&c);}',
                       '{LqNativeScope scope=lq_native_begin(4);Call c={.op=CYCLES,.counter=out};int status=invoke(cpu,&c);lq_native_end(scope);return status;}')
        text = replace(text, 'if(!status){g_free(cpu);*slot=NULL;}', 'if(!status){lq_native_dump(sizeof(Call));g_free(cpu);*slot=NULL;}')
    elif name == 'arm_instance.c':
        start = text.index('int lq_tcg_arm_instance_native_sync(')
        end = text.index('\nstatic int frequency_locked(', start)
        body = text[start:end]
        body = replace(body, 'int status=operation_begin(instance);if(status)return status;',
                       'LqNativeScope entry=lq_native_begin(7);\n    int status=operation_begin(instance);lq_native_end(entry);if(status)return status;')
        body = replace(body, 'status=lq_tcg_clock_publish_completed_single(instance->cpu);',
                       'LqNativeScope publish=lq_native_begin(5);\n    status=lq_tcg_clock_publish_completed_single(instance->cpu);lq_native_end(publish);')
        body = replace(body, 'if(!status)qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);',
                       'if(!status){LqNativeScope timers=lq_native_begin(6);qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);lq_native_end(timers);}')
        text = text[:start] + body + text[end:]
    elif name == 'arm_run.c':
        text = replace(text, 'LqTcgPreparedResult native;\n    if (!lq_tcg_host_run_prepared(runner->io, limit, execute, &native)) {',
                       'LqNativeScope prepared=lq_native_begin(8),host=lq_native_begin(9);\n    LqTcgPreparedResult native;\n    bool profile_ok=lq_tcg_host_run_prepared(runner->io, limit, execute, &native);lq_native_end(host);\n    if (!profile_ok) {lq_native_end(prepared);')
        text = replace(text, 'CPUState *cpu = runner->io->cpu;\n    bql_lock();',
                       'LqNativeScope completion=lq_native_begin(10);\n    CPUState *cpu = runner->io->cpu;\n    bql_lock();')
        text = replace(text, 'bql_unlock();\n    *result = answer;',
                       'bql_unlock();lq_native_end(completion);lq_native_end(prepared);\n    *result = answer;')
        text = replace(text, 'int exception = scope->execute(cpu);',
                       'LqNativeScope execute=lq_native_begin(11);\n        int exception = scope->execute(cpu);lq_native_end(execute);')
    else:
        raise AssertionError(name)
    # osdep must be first in each QEMU translation unit.
    return text.replace('#include "native-phase.h"\n', '', 1).replace('#include "qemu/osdep.h"',
                        '#include "qemu/osdep.h"\n#include "native-phase.h"', 1)


def main():
    if not __debug__: raise SystemExit('Run without Python -O')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--native-manifest', type=Path, required=True)
    p.add_argument('--benchmark', type=Path, required=True)
    p.add_argument('--output', type=Path, required=True)
    a = p.parse_args(); out = a.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    base = json.loads(a.native_manifest.read_text()); verify(base); assert base['passed']
    bench = json.loads((a.benchmark / 'report.json').read_text()); assert bench['passed']
    assert bench['providerSha256'] == base['providerSha256']
    inputs = json.loads((a.benchmark / 'inputs.json').read_text())
    inputs.update({str(f.resolve()): sha(f) for f in [a.native_manifest, a.benchmark / 'report.json', Path(__file__)]})
    exe = a.benchmark / 'benchmark.exe'; assert sha(exe) == bench['binarySha256']; inputs[str(exe.resolve())] = sha(exe)
    template = next(c['command'] for c in json.loads((a.benchmark / 'commands.json').read_text()) if c['name'] == 'measured-0-100000')
    assert template[-2] == '0' and template[4:7] == ['100', '100', '100000']
    env = dict(os.environ); env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;' + env['PATH']
    env.update(LASECSIMUL_LQEMU_CLOCK='rational', LASECSIMUL_LQEMU_IDLE_HORIZON='1', LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='0')
    commands = []; generated = {}; artifacts = {}; results = []

    def run(name, cmd, cwd=ROOT, expected=0):
        with (out / (name + '.log')).open('wb') as log:
            r = subprocess.run(cmd, env=env, cwd=cwd, stdout=log, stderr=subprocess.STDOUT, timeout=180)
        commands.append(dict(name=name, command=cmd, cwd=str(cwd), returncode=r.returncode)); save(out / 'commands.json', commands)
        assert r.returncode == expected, name
        return (out / (name + '.log')).read_text(encoding='utf-8', errors='replace')

    for stride in [67, 61]:
        folder = out / str(stride); folder.mkdir()
        header = folder / 'native-phase.h'; header.write_bytes(('#define LQ_NATIVE_STRIDE ' + str(stride) + '\n' + HEADER).encode())
        generated[str(header)] = sha(header); replacements = {}
        for row in base['commands']:
            src = next((Path(x) for x in row['command'] if x.endswith('.c')), None)
            if not src or src.name not in ['arm_engine.c', 'arm_instance.c', 'arm_run.c']: continue
            if not src.is_absolute(): src = Path(row['cwd']) / src
            assert sha(src) == base['sourceHashes'][str(src.resolve())]
            current = ROOT / 'engine/cpu/tcg' / src.name
            # Bind the accepted source semantically; CRLF/LF is recorded separately.
            assert current.read_text(encoding='utf-8') == src.read_text(encoding='utf-8'), src.name
            inputs[str(current)] = sha(current)
            dest = folder / src.name; dest.write_bytes(instrument(src.name, src.read_text(encoding='utf-8')).encode()); generated[str(dest)] = sha(dest)
            cmd = row['command'][:]; cmd[cmd.index('-c') + 1] = str(dest); cmd.insert(1, '-I' + str(folder))
            obj = folder / (src.stem + '.obj')
            for flag, value in [('-o', str(obj)), ('-MF', str(obj) + '.d'), ('-MQ', str(obj))]: cmd[cmd.index(flag) + 1] = value
            run(str(stride) + '-compile-' + src.stem, cmd, row['cwd']); replacements[row['output']] = str(obj); artifacts[str(obj)] = sha(obj)
        assert len(replacements) == 3
        link = base['linkCommand'][:]; index = next(i for i, x in enumerate(link) if x.startswith('@'))
        objects = shlex.split(Path(link[index][1:]).read_text()); assert all(objects.count(x) == 1 for x in replacements)
        rsp = folder / 'objects.rsp'; rsp.write_bytes(('\n'.join(shlex.quote(replacements.get(x, x)) for x in objects) + '\n').encode()); generated[str(rsp)] = sha(rsp)
        link[index] = '@' + str(rsp); dll = folder / 'profile.dll'; link[link.index('-o') + 1] = str(dll)
        link = [('-Wl,-Map,' + str(folder / 'profile.map')) if x.startswith('-Wl,-Map,') else x for x in link]
        run(str(stride) + '-link', link, base['commands'][0]['cwd']); artifacts[str(dll)] = sha(dll)
        for repeat in range(3):
            cmd = template[:]; cmd[1] = str(dll)
            text = run(str(stride) + '-run-' + str(repeat), cmd)
            record = json.loads(next(x.split('=', 1)[1] for x in text.splitlines() if x.startswith('checkedIrqBench=')))
            profile = json.loads(next(x.split('=', 1)[1] for x in text.splitlines() if x.startswith('nativeIrqProfile=')))
            assert record['passed'] and record['interrupts'] == 10000 and record['affinityRestored'] and not record['profileEnabled']
            assert profile['stride'] == stride and profile['frequency'] > 0
            for name, v in profile['phases'].items():
                assert 0 < v['samples'] <= v['calls'], name
                v['estimatedNs'] = v['sampleTicks'] * 1e9 / profile['frequency'] * v['calls'] / v['samples']
            results.append(dict(stride=stride, repeat=repeat, benchmark=record, profile=profile)); save(out / 'runs.json', results)
    verify(base)
    for f, h in {**inputs, **generated, **artifacts}.items(): assert sha(f) == h, f
    summary = {str(s): {name: statistics.median(r['profile']['phases'][name]['estimatedNs'] for r in results if r['stride'] == s)
               for name in results[0]['profile']['phases']} for s in [67, 61]}
    save(out / 'report.json', dict(passed=True, inputs=inputs, generated=generated, artifacts=artifacts, commands=commands,
         results=results, summary=summary, nativeUnitsRebuilt=3, nativeUnitsTotal=base['sourceUnits'],
         scope='Inclusive sampled owner lifetime including warmup and stop; diagnostic DLL timings are not throughput gains',
         acceptedProviderUnchanged=True, grantsChanged=False, historicalRegressionResolved=False))
    print(json.dumps(dict(passed=True, output=str(out), summary=summary)))


if __name__ == '__main__': main()
