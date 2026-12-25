"""Experimental deterministic tie ordering for the bound ARM decoder generator.
Does not establish equivalence to historical generated C or accept a recipe.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import sys


def stable_order(graph, cycle_error=ValueError, observations=None):
    data = {name:set(deps) for name,deps in (graph or {}).items()}
    assert all(isinstance(n,str) and all(isinstance(d,str) for d in deps) for n,deps in data.items())
    original = {name:sorted(deps) for name,deps in data.items()}
    missing = set().union(*data.values())-data.keys() if data else set()
    data.update((name,set()) for name in sorted(missing))
    result = []
    while data:
        ready = sorted(name for name,deps in data.items() if not deps)
        if not ready:
            raise cycle_error('nodes are in a cycle',sorted(data))
        result.extend(ready)
        selected = set(ready)
        data = {name:deps-selected for name,deps in data.items() if name not in selected}
    positions = {name:i for i,name in enumerate(result)}
    assert len(positions) == len(result) and set(result) == set(original)|missing
    assert all(positions[dep] < positions[name] for name,deps in original.items() for dep in deps)
    if observations is not None:
        observations.append(dict(graph=original,order=result,dependenciesRespected=True))
    return result


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--script',type=Path,required=True)
    p.add_argument('--report',type=Path,required=True)
    p.add_argument('--capture-field-blocks',type=Path)
    p.add_argument('arguments',nargs=argparse.REMAINDER)
    a = p.parse_args()
    assert a.script.name == 'decodetree.py'
    args = a.arguments[1:] if a.arguments[:1] == ['--'] else a.arguments
    sys.argv = [str(a.script),*args]
    namespace = runpy.run_path(str(a.script),run_name='bound_decoder',init_globals={'exit':sys.exit,'quit':sys.exit})
    generator_globals = namespace['main'].__globals__
    observations = []
    blocks = []
    original_fields = generator_globals['General'].output_fields

    def output_fields(self,indent,formatter):
        stream = generator_globals['output_fd']
        start = stream.tell()
        original_fields(self,indent,formatter)
        end = stream.tell()
        graph = {name:sorted(field.referenced_fields()) for name,field in self.fields.items()}
        nodes = set(graph).union(*(set(deps) for deps in graph.values()))
        blocks.append(dict(start=start,end=end,graph=graph,lvalues={name:formatter(name) for name in sorted(nodes)}))

    def ordered(self):
        return stable_order(self.graph,generator_globals['CycleError'],observations)

    generator_globals['TopologicalSorter'].static_order = ordered
    if a.capture_field_blocks:
        generator_globals['General'].output_fields = output_fields
    status = 0
    try:
        namespace['main']()
    except SystemExit as exc:
        status = exc.code if isinstance(exc.code,int) else 1 if exc.code else 0
    assert status == 0
    if a.capture_field_blocks:
        a.capture_field_blocks.write_text(json.dumps(blocks,indent=2)+'\n',encoding='utf-8',newline='\n')
    report = dict(passed=True,policy='sorted-ready-layers-v1',scriptSha256=hashlib.sha256(a.script.read_bytes()).hexdigest(),
        ownRunnerSha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),graphs=observations,
        isolated=bool(sys.flags.isolated),siteDisabled=bool(sys.flags.no_site),
        historicalOutputEquivalenceProved=False,recipeAccepted=False)
    a.report.write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8',newline='\n')


if __name__ == '__main__':
    main()
