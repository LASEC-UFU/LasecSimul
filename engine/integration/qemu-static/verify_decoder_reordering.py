"""Certify the scope of generated ARM field reordering; helper purity is open.
This is a structural certificate, not acceptance of generated C or a recipe.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import zipfile
from native_packet_sdk import save,sha


def check_blocks(before,after,blocks):
    assert len(before)==len(after),'decoder byte length changed'
    previous = 0
    helpers = Counter()
    certificates = []
    assignment = re.compile(rb'(?P<indent> *)(?P<lhs>[A-Za-z_][A-Za-z_0-9.>\-]*) = (?P<rhs>[^\r\n]+);\r?\n')
    for index,block in enumerate(blocks):
        start,end = block['start'],block['end']
        assert previous<=start<=end<=len(before),'overlapping field blocks'
        assert before[previous:start]==after[previous:start],('bytes outside field blocks changed',index)
        b,c = before[start:end],after[start:end]

        def statements(raw):
            rows = list(assignment.finditer(raw))
            assert b''.join(row.group() for row in rows)==raw,('non-assignment in field block',index)
            result = {row['lhs'].decode():row['rhs'].decode() for row in rows}
            assert len(rows)==len(result),'duplicate assignment target'
            return rows,result

        old_rows,old_statements = statements(b)
        new_rows,new_statements = statements(c)
        assert old_statements==new_statements,('field expression changed',index)
        assert Counter(row.group() for row in old_rows)==Counter(row.group() for row in new_rows),'assignment bytes changed'
        graph,targets = block['graph'],block['lvalues']
        assert set(new_statements)=={targets[name] for name in graph},'field coverage differs'
        for rows in (old_rows,new_rows):
            positions = {row['lhs'].decode():i for i,row in enumerate(rows)}
            assert all(positions[targets[dep]]<positions[targets[name]] for name,deps in graph.items() for dep in deps if dep in graph),'field dependency reversed'
        referenced = {}
        for name,deps in graph.items():
            expression = new_statements[targets[name]]
            actual = sorted(n for n,lhs in targets.items() if re.search(r'(?<![\w.])'+re.escape(lhs)+r'\b',expression))
            assert set(actual)<=set(deps),('undeclared field reference',index,name,actual,deps)
            # Find direct member reads that were not in even the referenced
            # graph nodes, so the dependency test cannot omit a new name.
            prefix = targets[name].rsplit('->',1)[0]+'->' if '->' in targets[name] else targets[name].rsplit('.',1)[0]+'.'
            members = set(re.findall(re.escape(prefix)+r'[A-Za-z_][A-Za-z_0-9]*',expression))
            assert members<={targets[n] for n in actual},('unbound member read',index,name)
            referenced[name] = actual
            helpers.update(re.findall(r'\b([A-Za-z_][A-Za-z_0-9]*)\s*\(',expression))
        prefixes = {lhs.rsplit('->',1)[0]+'->' if '->' in lhs else lhs.rsplit('.',1)[0]+'.' for lhs in new_statements}
        assert len(prefixes)<=1,'mixed aggregate targets'
        certificates.append(dict(index=index,start=start,end=end,fields=len(graph),
            originalBlockSha256=hashlib.sha256(b).hexdigest(),canonicalBlockSha256=hashlib.sha256(c).hexdigest(),
            assignmentPermutationOnly=True,dependenciesRespected=True,memberReadsBound=True))
        previous = end
    assert before[previous:]==after[previous:],'trailing decoder bytes changed'
    return dict(blocks=certificates,helpers=dict(sorted(helpers.items())),
        bytesOutsideFieldAssignmentsEqual=True,fieldExpressionsEqual=True,
        helperPurityProved=False,semanticEquivalenceProved=False)


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('probe','evidence','generator-packet','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a = p.parse_args()
    probe = json.loads((a.probe/'report.json').read_text())
    assert probe['passed'] and not probe['recipeAccepted']
    packet = a.generator_packet.resolve()
    recipe = json.loads((packet/'recipe.json').read_text())
    with zipfile.ZipFile(a.evidence) as z:
        assert z.read('history/packet-v5-exit-fixed/recipe.json')==(packet/'recipe.json').read_bytes()
    plan_file = packet/recipe['generation']['plan']
    assert sha(plan_file)==recipe['generation']['planSha256']
    plan = json.loads(plan_file.read_text())
    commands = [row for row in plan['commands'] if row['kind']=='decoder']
    assert len(commands)==8
    out = a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    source = out/'source'
    source.mkdir()
    # Reconstruct only the bound source prerequisites needed by decodetree.
    for name in plan['addedInputs']:
        dest = source/name[3:]
        dest.parent.mkdir(parents=True,exist_ok=True)
        assert sha(packet/name)==recipe['files'][name]['templateSha256']
        shutil.copy2(packet/name,dest)
    cwd = source/'native/out-module'
    cwd.mkdir(parents=True)
    runner = Path(__file__).with_name('native_decoder_order.py').resolve()
    inputs = {str(p.resolve()):sha(p) for p in (Path(__file__),runner,a.probe/'report.json',a.evidence,packet/'recipe.json',plan_file)}
    results = []
    historical_report_file = next(Path(n) for n in probe['inputs'] if n.endswith('native regenerated build\\report.json') or n.endswith('native regenerated build/report.json'))
    historical_source = historical_report_file.parent/'source/native/out-module'
    for index,row in enumerate(commands):
        target = cwd/row['output']
        target.parent.mkdir(parents=True,exist_ok=True)
        expanded = [v.replace('@@SOURCE@@',source.as_posix()) for v in row['arguments']]
        script = cwd/expanded[0]
        args = expanded[1:]
        report = out/('decoder-%d.json'%index)
        spans = out/('blocks-%d.json'%index)
        command = [sys.executable,'-I','-S','-B',str(runner),'--script',str(script),'--report',str(report),
            '--capture-field-blocks',str(spans),'--',*args]
        run = subprocess.run(command,cwd=cwd,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        assert run.returncode==0 and not run.stdout,run.stderr.decode(errors='replace')
        actual = target.read_bytes()
        old = historical_source/row['output']
        assert sha(old)==probe['originalDecoderHashes'][str(a.probe.resolve()/'source/native/out-module'/row['output'])]
        assert hashlib.sha256(actual).hexdigest()==probe['canonicalDecoderHashes'][str(a.probe.resolve()/'source/native/out-module'/row['output'])], 'canonical regeneration differs'
        block_data = json.loads(spans.read_text())
        certificate = check_blocks(old.read_bytes(),actual,block_data)
        results.append(dict(output=row['output'],command=command,certificate=certificate,
            blockMetadata=str(spans),blockMetadataSha256=sha(spans),generationReport=str(report),generationReportSha256=sha(report)))
        save(out/'progress.json',results)
    for name,digest in inputs.items():
        assert sha(name)==digest,name
    helper_counts = Counter()
    for row in results:
        helper_counts.update(row['certificate']['helpers'])
    save(out/'report.json',dict(passed=True,inputs=inputs,decoders=results,helpers=dict(sorted(helper_counts.items())),
        fieldBlocks=sum(len(r['certificate']['blocks']) for r in results),
        structuralReorderingVerified=True,helperPurityProved=False,semanticEquivalenceProved=False,
        recipeAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,decoders=8,fieldBlocks=sum(len(r['certificate']['blocks']) for r in results),helpers=sorted(helper_counts))),flush=True)


if __name__ == '__main__':
    main()
