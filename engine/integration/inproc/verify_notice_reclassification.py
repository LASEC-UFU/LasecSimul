"""Check notice-only classification changes against the unchanged accepted build.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
from audit_notices import audit, sha


def verify(before_path, after_path, inventory, source, build, acceptance, dll, exe):
    before = json.loads(before_path.read_text())
    after = json.loads(after_path.read_text())
    if not before['passed'] or after != audit(inventory, source, build, acceptance, dll, exe):
        raise ValueError('notice audit is not reproducible from the accepted build')
    for field in ('inventorySha256', 'acceptanceSha256', 'dllSha256', 'exeSha256', 'qemuLicenseSha256', 'unresolvedObjects'):
        if before[field] != after[field]: raise ValueError('producer changed: '+field)
    previous = {(r['section'], r['path']): r for r in before['records']}
    current = {(r['section'], r['path']): r for r in after['records']}
    if set(previous) != set(current): raise ValueError('audit input set changed')
    changes, evidence_only, tightened = [], [], []
    known = {'GPL-2.0-or-later', 'GPL-3.0-or-later', 'LGPL-2.0-or-later', 'LGPL-2.1-or-later', 'LGPL-3.0-or-later'}
    for key, new in current.items():
        old = previous[key]
        for field in ('section', 'path', 'sha256', 'objects'):
            if old[field] != new[field]: raise ValueError('compiled input changed: '+new['path'])
        if old == new: continue
        if old['attention'] == 'none' and new['attention'] == 'review' and new['license'] == 'mixed-GNU-permissive-notices':
            if not new.get('notices') or not new.get('permissiveNotices'):
                raise ValueError('mixed notice evidence missing')
            tightened.append({'section': key[0], 'path': new['path'], 'sha256': new['sha256'],
                              'beforeLicense': old['license'], 'notices': new['notices'],
                              'permissiveNotices': new['permissiveNotices']})
            continue
        if old['license'] == new['license'] and old['attention'] == new['attention']:
            if {k for k in set(old) | set(new) if old.get(k) != new.get(k)} - {'notices'}:
                raise ValueError('unexpected evidence-only change')
            evidence_only.append(new['path']); continue
        if (old['attention'], old['license'], new['attention']) != ('review', 'unresolved-notice', 'none') or new['license'] not in known:
            raise ValueError('unsupported classification change: '+new['path'])
        name = new['path']
        path = build/name.removeprefix('@build/') if name.startswith('@build/') else source/name
        text = path.read_bytes().decode('utf-8', errors='replace')
        guard = re.match(r'\s*#ifndef[ \t]+(\w+)[ \t]*\r?\n[ \t]*#define[ \t]+\1[ \t]*\r?\n', text)
        if guard: text = text[guard.end():]
        comments = re.match(r'(?:\s|/\*.*?\*/|//[^\n]*(?:\n|$))*', text, re.S)[0]
        flat = ' '.join(re.sub(r'[*/#]', ' ', comments).split())
        witnesses = [notice for notice in new['notices'] if notice in flat]
        if not witnesses: raise ValueError('recognized grant is not in leading comments: '+name)
        changes.append({'section': key[0], 'path': name, 'sha256': new['sha256'],
                        'before': {'license': old['license'], 'attention': old['attention']},
                        'after': {'license': new['license'], 'attention': new['attention']},
                        'leadingCommentWitnesses': witnesses})
    return {'passed': True, 'scope': 'explicit notice recognition only; not rewrites, compatibility or distribution approval',
            'beforeAuditSha256': sha(before_path.read_bytes()), 'afterAuditSha256': sha(after_path.read_bytes()),
            'inventorySha256': after['inventorySha256'], 'acceptanceSha256': after['acceptanceSha256'],
            'dllSha256': after['dllSha256'], 'exeSha256': after['exeSha256'],
            'verifierSha256': sha(Path(__file__).read_bytes()), 'inputCount': len(current),
            'recognizedGrants': len(changes), 'recognizedByLicense': dict(Counter(c['after']['license'] for c in changes)),
            'beforeAttention': before['attention'], 'afterAttention': after['attention'],
            'evidenceOnlyChanges': evidence_only, 'newlyFlaggedMixedNotices': tightened, 'changes': changes}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('before', 'after', 'inventory', 'source', 'build', 'acceptance', 'dll', 'exe', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    result = verify(args.before, args.after, args.inventory, args.source, args.build, args.acceptance, args.dll, args.exe)
    args.output.write_text(json.dumps(result, indent=2)+'\n', encoding='utf-8')
    print(f"Verified {result['recognizedGrants']} complete grants; unchanged producer and input bytes")
