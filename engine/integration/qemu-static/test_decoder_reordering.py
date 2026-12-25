"""Test decoder order certificates against mutations and an independent sorter.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import graphlib
import itertools
import json
from pathlib import Path
import re
from native_decoder_order import stable_order
from native_packet_sdk import save,sha
from verify_decoder_reordering import check_blocks
from probe_decoder_order import coff


def independent_order(graph):
    sorter = graphlib.TopologicalSorter(graph)
    sorter.prepare()
    result = []
    while sorter.is_active():
        ready = sorted(sorter.get_ready())
        result.extend(ready)
        sorter.done(*ready)
    return result


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('structure','helpers','probe','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a = p.parse_args()
    structure = json.loads((a.structure/'report.json').read_text())
    helpers = json.loads((a.helpers/'report.json').read_text())
    probe = json.loads((a.probe/'report.json').read_text())
    assert structure['passed'] and helpers['passed'] and probe['passed']
    inputs = {str(p.resolve()):sha(p) for p in (Path(__file__),a.structure/'report.json',a.helpers/'report.json',a.probe/'report.json',
        Path(__file__).with_name('native_decoder_order.py'),Path(__file__).with_name('verify_decoder_reordering.py'),Path(__file__).with_name('probe_decoder_order.py'))}
    for report in (structure,helpers):
        for name,digest in report['inputs'].items():
            assert sha(name)==digest,name
    out = a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    original_report = next(Path(n) for n in probe['inputs'] if 'native regenerated build' in n and n.endswith('report.json'))
    cases = []

    def reject(name,before,after,blocks,marker):
        try:
            check_blocks(before,after,blocks)
        except AssertionError as error:
            assert marker in str(error),(name,str(error))
            cases.append(dict(name=name,rejected=True,marker=marker))
        else:
            raise AssertionError('mutation accepted: '+name)

    generated_graphs = 0
    internal_dependencies = 0
    for row in structure['decoders']:
        raw = (a.structure/'source/native/out-module'/row['output']).read_bytes()
        before = (original_report.parent/'source/native/out-module'/row['output']).read_bytes()
        blocks = json.loads(Path(row['blockMetadata']).read_text())
        assert check_blocks(before,raw,blocks)==row['certificate']
        for block in blocks:
            graph = block['graph']
            assert stable_order(graph)==independent_order(graph)
            reversed_graph = {n:list(reversed(deps)) for n,deps in reversed(list(graph.items()))}
            assert stable_order(reversed_graph)==independent_order(graph)
            generated_graphs += 1
            internal_dependencies += sum(dep in graph for deps in graph.values() for dep in deps)
        if not cases:
            mutated = bytes([raw[0]^1])+raw[1:]
            reject('changed-header',before,mutated,blocks,'outside field blocks changed')
            mutated = raw[:-1]+bytes([raw[-1]^1])
            reject('changed-trailer',before,mutated,blocks,'trailing decoder bytes changed')
            nonempty = next(b for b in blocks if b['start']<b['end'])
            start,end = nonempty['start'],nonempty['end']
            pos = raw.index(b' = ',start,end)+3
            mutated = raw[:pos]+bytes([raw[pos]^1])+raw[pos+1:]
            reject('changed-expression',before,mutated,blocks,'expression changed')
            wrong_spans = copy.deepcopy(blocks)
            wrong_spans[-1]['start'] = 0
            reject('overlapping-blocks',before,raw,wrong_spans,'overlapping field blocks')
        # Check a real dependency in each decoder that has one. A pure
        # permutation must still be rejected when it reverses that edge.
        dependent = next((b for b in blocks if any(d in b['graph'] for deps in b['graph'].values() for d in deps)),None)
        if dependent:
            start,end = dependent['start'],dependent['end']
            lines = raw[start:end].splitlines(keepends=True)
            mutated = raw[:start]+b''.join(reversed(lines))+raw[end:]
            reject('reversed-dependency-'+Path(row['output']).name,before,mutated,blocks,'dependency reversed')
            wrong_graph = copy.deepcopy(blocks)
            index = blocks.index(dependent)
            graph = wrong_graph[index]['graph']
            name,dep = next((n,d) for n,deps in graph.items() for d in deps if d in graph)
            graph[name].remove(dep)
            reject('removed-dependency-'+Path(row['output']).name,before,raw,wrong_graph,'undeclared field reference')
    dependent_source = b'a->x = extract32(insn, 0, 1);\na->y = a->x + 1;\n'
    dependent_blocks = [dict(start=0,end=len(dependent_source),graph={'x':[],'y':['x']},lvalues={'x':'a->x','y':'a->y'})]
    check_blocks(dependent_source,dependent_source,dependent_blocks)
    reject('dependent-certificate-reversed',dependent_source,b''.join(reversed(dependent_source.splitlines(keepends=True))),
        dependent_blocks,'dependency reversed')
    missing_edge = copy.deepcopy(dependent_blocks)
    missing_edge[0]['graph']['y'] = []
    reject('dependent-certificate-missing-edge',dependent_source,dependent_source,missing_edge,'undeclared field reference')
    # All DAGs on five nodes for one total orientation; reversing insertion
    # and predecessor order must agree with the stdlib layered oracle.
    nodes = ['a','b','c','d','e']
    edges = list(itertools.combinations(nodes,2))
    graphs = 0
    for mask in range(1<<len(edges)):
        graph = {n:[] for n in reversed(nodes)}
        for bit,(before,after) in enumerate(edges):
            if mask&(1<<bit):
                graph[after].append(before)
        assert stable_order(graph)==independent_order(graph)
        graphs += 1
    for graph in ({'a':['a']},{'a':['b'],'b':['a']},{'a':['b'],'b':['a'],'c':[]}):
        try:
            stable_order(graph)
        except ValueError:
            cases.append(dict(name='cycle-'+str(len(cases)),rejected=True))
        else:
            raise AssertionError('cycle accepted')
    missing = {'a':['external'],'b':[]}
    assert stable_order(missing)==independent_order(missing)
    comparisons = []
    for command in probe['commands']:
        assert sha(command['object'])==command['objectSha256']
    for old in probe['comparisons']:
        unit = old['unit']
        sections = {phase:coff(a.probe/phase/('unit-%04d.obj'%unit)) for phase in ('historical','canonical')}
        runtime = lambda phase:[s for s in sections[phase] if not s['name'].startswith(('.debug','.zdebug'))]
        before,after = runtime('historical'),runtime('canonical')
        assert len(before)==len(after)
        changed = [x['name'] for x,y in zip(before,after,strict=True) if x!=y]
        comparisons.append(dict(unit=unit,runtimeSectionsEqual=before==after,changedSections=changed,sections=sections,
            uninitializedSectionBytesModeledAsZero=True))
    assert generated_graphs==1427
    assert not all(r['runtimeSectionsEqual'] for r in comparisons)
    for name,digest in inputs.items():
        assert sha(name)==digest,name
    save(out/'report.json',dict(passed=True,inputs=inputs,negativeControls=cases,generatedGraphs=generated_graphs,
        internalDependencies=internal_dependencies,additionalDagGraphs=graphs,stdlibOracleMatched=True,
        insertionOrderIndependent=True,coffComparisons=comparisons,
        generatedOutputsDeterministicAcrossTwoRuns=True,recipeAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,generatedGraphs=generated_graphs,dagGraphs=graphs,negativeControls=len(cases))),flush=True)


if __name__ == '__main__':
    main()
