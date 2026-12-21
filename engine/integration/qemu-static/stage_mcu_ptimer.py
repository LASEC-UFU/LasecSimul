#!/usr/bin/env python3
"""Stage the owned timer after the accepted MCU profile, in a development copy.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path

ROOT=Path(__file__).resolve().parents[3]
MARKER='.lqemu-owned-ptimer.json'
TRACE_BASE_SHA='a69344b98943bf1db41d82f920ce0226ebab355070e5e8e42ef74e141a8312b6'
LOG_BASE_SHA='27b7f1da4c006d5270894eb8d74e940a1bd8b7b4324c7c90e087c47339362e69'

def sha(data):
    return hashlib.sha256(data).hexdigest()

def stage(target,inventory_path,check=False):
    target=target.resolve()
    inventory=json.loads(inventory_path.read_text())
    recorded={**inventory['sources'],**inventory['includes']}
    sources={
        'hw/core/ptimer.c':ROOT/'engine/cpu/tcg/ptimer_owned.c',
        'include/hw/ptimer.h':ROOT/'engine/cpu/tcg/ptimer_owned.h',
    }
    outputs={name:path.read_bytes() for name,path in sources.items()}
    marker=target/MARKER
    prior=json.loads(marker.read_text()) if marker.exists() else {}
    trace='trace/meson.build'
    raw=(target/trace).read_bytes()
    if sha(raw) not in (TRACE_BASE_SHA,prior.get('outputs',{}).get(trace)):
        raise ValueError('unrecorded changes in '+trace)
    old="item.full_path().split('/')[-1].underscorify()"
    new="item.full_path().replace('\\\\', '/').split('/')[-1].underscorify()"
    text=raw.decode()
    if text.count(old)==1:text=text.replace(old,new)
    elif text.count(new)!=1:raise ValueError('trace path anchor is not unique')
    outputs[trace]=text.encode()
    recorded[trace]={'sha256':TRACE_BASE_SHA}
    log='scripts/tracetool/backend/log.py'
    raw=(target/log).read_bytes()
    if sha(raw) not in (LOG_BASE_SHA,prior.get('outputs',{}).get(log)):
        raise ValueError('unrecorded changes in '+log)
    old='event_filename=os.path.relpath(event.filename),'
    new="event_filename=os.path.relpath(event.filename).replace('\\\\', '/'),"
    text=raw.decode()
    if text.count(old)==1:text=text.replace(old,new)
    elif text.count(new)!=1:raise ValueError('trace log path anchor is not unique')
    outputs[log]=text.encode()
    recorded[log]={'sha256':LOG_BASE_SHA}
    # Validate every destination before changing either one. The accepted
    # inventory anchors the originals, not an arbitrary dirty worktree HEAD.
    for name,payload in outputs.items():
        current=(target/name).read_bytes()
        if current==payload:continue
        if check:raise ValueError('installed owned timer differs: '+name)
        baseline=recorded[name]['sha256']
        known=prior.get('outputs',{}).get(name)
        if sha(current) not in (baseline,known):
            raise ValueError('unrecorded changes in '+name)
    result=dict(scope='Owned timer and Windows trace-generator path normalization; experimental MCU profile, not production or license approval',
        inventorySha256=sha(inventory_path.read_bytes()),
        sources={str(p.relative_to(ROOT).as_posix()):sha(p.read_bytes())
                 for p in (*sources.values(),Path(__file__).resolve())},
        originals={name:recorded[name]['sha256'] for name in outputs},
        outputs={name:sha(payload) for name,payload in outputs.items()})
    if not check:
        for name,payload in outputs.items():
            path=target/name
            if path.read_bytes()!=payload:path.write_bytes(payload)
        payload=(json.dumps(result,indent=2)+'\n').encode()
        if not marker.exists() or marker.read_bytes()!=payload:marker.write_bytes(payload)
    return result

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('qemu_worktree',type=Path)
    parser.add_argument('--inventory',type=Path,required=True)
    parser.add_argument('--check',action='store_true')
    args=parser.parse_args()
    stage(args.qemu_worktree,args.inventory,args.check)
    print('Owned MCU timer '+('checked' if args.check else 'staged')+': four files')
