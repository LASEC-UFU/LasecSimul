"""Read-only source inventory for the LQEMU architectural audit.
Writes only the explicitly supplied audit output directory. No builds/deletes.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse, collections, hashlib, json, re, subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

def git(*args):
    return subprocess.check_output(['git', *args], cwd=ROOT).decode('utf-8', 'replace')

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    p = argparse.ArgumentParser(); p.add_argument('--output', type=Path, required=True)
    a = p.parse_args(); a.output.mkdir(parents=True, exist_ok=True)
    tracked = git('ls-files').splitlines()
    suffixes = {'.c', '.h', '.cpp', '.hpp', '.inc', '.py', '.xml', '.cmake', '.md', '.json', '.txt'}
    def selected(name):
        return ((name.startswith('engine/') and '/results/' not in name and '/build/' not in name)
                or name.startswith(('core/src/mcu/', 'core/include/', 'mcu-adapters/', 'devices/'))
                or name in ('core/CMakeLists.txt', 'core/src/simulation/Scheduler.cpp',
                            'core/src/simulation/EventQueue.hpp', 'core/src/simulation/SignalEngine.cpp',
                            'docs/84-auditoria-lqemu.md', 'docs/85-lqemu-etapas.md'))
    files = []
    for name in tracked:
        path = ROOT / name
        if not selected(name) or not path.is_file() or (path.suffix not in suffixes and path.name != 'CMakeLists.txt'): continue
        raw = path.read_bytes(); text = raw.decode('utf-8', 'replace')
        files.append(dict(path=name, sha256=hashlib.sha256(raw).hexdigest(), bytes=len(raw),
                          spdx=re.findall(r'SPDX-License-Identifier:\s*([^\r\n*]+)', text),
                          includes=re.findall(r'^\s*#\s*include\s*[<"]([^>"]+)', text, re.M),
                          symbols=re.findall(r'^\s*(?:typedef\s+)?(?:struct|class|enum)\s+(\w+)', text, re.M),
                          semanticStatus='G: individual semantic review not implied by inventory'))
    by_base = collections.defaultdict(list)
    for item in files: by_base[Path(item['path']).name].append(item['path'])
    edges=[]; unresolved=[]
    for item in files:
        for inc in item['includes']:
            local=(ROOT/Path(item['path']).parent/inc).resolve()
            matches=[str(local.relative_to(ROOT)).replace('\\','/')] if local.is_file() and local.is_relative_to(ROOT) else [n for n in by_base[Path(inc).name] if n.endswith(inc)]
            if len(matches)==1: edges.append([item['path'],matches[0]])
            else: unresolved.append(dict(source=item['path'], include=inc, candidates=matches))
    graph=collections.defaultdict(list)
    for src,dst in edges: graph[src].append(dst)
    index={}; low={}; stack=[]; active=set(); cycles=[]
    def visit(v):
        index[v]=low[v]=len(index);stack.append(v);active.add(v)
        for w in graph[v]:
            if w not in index: visit(w);low[v]=min(low[v],low[w])
            elif w in active:low[v]=min(low[v],index[w])
        if low[v]==index[v]:
            group=[]
            while True:
                w=stack.pop();active.remove(w);group.append(w)
                if w==v:break
            if len(group)>1:cycles.append(sorted(group))
    for item in files:
        if item['path'] not in index:visit(item['path'])
    status=git('status','--porcelain=v1')
    untracked={}
    for name in ('docs/estudo-stm32-qemu.md','docs/estudo-stm32f411-blackpill.md'):
        if (ROOT/name).exists():untracked[name]=digest(ROOT/name)
    reports=[]
    for path in sorted((ROOT/'engine/integration/qemu-static/results').glob('*campaign.json')):
        r=json.loads(path.read_text(encoding='utf-8'))
        evidence=r.get('evidence',{}); proof=None
        if isinstance(evidence,dict) and evidence.get('sha256') and evidence.get('path'):
            zip_path=path.parent/Path(evidence['path']).name
            if zip_path.exists():proof=digest(zip_path)==evidence['sha256']
        reports.append(dict(path=str(path.relative_to(ROOT)).replace('\\','/'),sha256=digest(path),
                            passed=r.get('passed'),cases=r.get('cases'),scope=r.get('scope'),
                            evidenceArchiveHashMatches=proof))
    state=dict(commit=git('rev-parse','HEAD').strip(),branch=git('branch','--show-current').strip(),
               worktree=status,untrackedPreserved=untracked,trackedPaths=tracked,
               trackedGitObjects=git('ls-files','--stage').splitlines(),
               inventoryScope='Selected engine/Core/adapter/device source and docs, not a semantic review of every file',
               fileCount=len(files),cycles=cycles,unresolvedIncludeCount=len(unresolved))
    for name,value in (('estado-referencia.json',state),('inventario-fontes.json',files),
                       ('dependencias-includes.json',dict(edges=edges,unresolved=unresolved,cycles=cycles)),
                       ('campanhas-index.json',reports)):
        (a.output/name).write_bytes((json.dumps(value,indent=2,ensure_ascii=False)+'\n').encode())
    (a.output/'historico-engine.tsv').write_bytes(git('log','--format=%H%x09%P%x09%aI%x09%s','--','engine','core/src/mcu/lqemu').encode())
    print(json.dumps(dict(files=len(files),edges=len(edges),cycles=len(cycles),campaigns=len(reports))))

if __name__=='__main__':main()
