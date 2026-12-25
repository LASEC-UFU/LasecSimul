# SPDX-License-Identifier: GPL-3.0-or-later
"""Replace one actual-main object and stage the private experimental VPI pair."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
from assemble_fpga_runtime_pair import arguments
from test_service_api import ROOT, sha, save, vc_environment


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for key in ('assembly', 'experiment', 'output'): p.add_argument('--' + key, type=Path, required=True)
    a = p.parse_args(); out = a.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    baseline = json.loads(a.assembly.read_text()); experiment = json.loads(a.experiment.read_text())
    assert baseline['passed'] and baseline['realApplicationEntrypoint'] and experiment['passed'] and not experiment['promoted']
    protected = {str(a.assembly.resolve()): sha(a.assembly), str(a.experiment.resolve()): sha(a.experiment)}
    # Baseline artifacts are immutable, including all five actual-main objects.
    for report in (baseline, experiment):
        for file, digest in report['artifacts'].items():
            assert sha(file) == digest, file; protected[file] = digest
    for file, digest in experiment['inputs'].items():
        assert sha(file) == digest, file; protected[file] = digest
    node = Path(shutil.which('node')); env = vc_environment(); env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;' + env['PATH']
    inputs = {str(Path(__file__).resolve()): sha(__file__), str(ROOT / 'scripts/fpga-runtime-pair.js'): sha(ROOT / 'scripts/fpga-runtime-pair.js')}
    source_root = out / 'feature-source'; source_root.mkdir()
    names = json.loads(subprocess.check_output([str(node), '-e', 'console.log(JSON.stringify(require(process.argv[1]).SOURCES));', str(ROOT / 'scripts/fpga-runtime-pair.js')], text=True))
    for name in names:
        target = source_root / name; target.parent.mkdir(parents=True, exist_ok=True)
        file = ROOT / name
        if name == 'core/src/fpga/GhdlArenaBridge.cpp': file = a.experiment.parent / 'source/bounded-bridge.cpp'
        if name == 'fpga/ghdl-vpi/lasecsimul_vpi.c': file = a.experiment.parent / 'source/bounded-vpi.c'
        shutil.copy2(file, target); inputs[str(target)] = sha(target)
    common = baseline['reusedCommonObjects']
    bridge = next(row for row in common if row['source'].endswith('GhdlArenaBridge.cpp'))
    build = next(Path(bridge['object']).parents[i] for i in range(5) if (Path(bridge['object']).parents[i] / 'compile_commands.json').is_file())
    database = build / 'compile_commands.json'; inputs[str(database)] = sha(database)
    row = next(row for row in json.loads(database.read_text()) if '/lasecsimul-core.dir/' in row['output'].replace('\\', '/') and row['file'].endswith('GhdlArenaBridge.cpp'))
    candidate_source = source_root / 'core/src/fpga/GhdlArenaBridge.cpp'
    obj = out / 'GhdlArenaBridge.obj'
    args = arguments(row)
    args = [('/Fo' + str(obj)) if value.startswith('/Fo') else ('/Fd' + str(out) + '/') if value.startswith('/Fd') else value for value in args]
    args[-1] = str(candidate_source)
    args.insert(1, '/I' + str(ROOT / 'core/src/fpga'))
    commands = []
    def run(name, command):
        log = out / (name + '.log'); command = list(map(str, command))
        with log.open('wb') as stream:
            result = subprocess.run(command, cwd=build, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=180)
        commands.append(dict(name=name, command=command, returncode=result.returncode, log=log.name, sha256=sha(log)))
        save(out / 'commands.json', commands)
        assert result.returncode == 0, (name, log.read_text(errors='replace')[-2000:])
    run('compile-bridge', args)
    objects = []
    for item in common + baseline['compiledMainUnits']:
        file = Path(item['object']); assert sha(file) == item['sha256']
        protected[str(file)] = item['sha256']; objects.append(obj if item is bridge else file)
    assert len(objects) == 85 and objects.count(obj) == 1
    bundle = out / 'extension with spaces/bundled'
    core = bundle / 'core/build/Release/lasecsimul-core.exe'; core.parent.mkdir(parents=True)
    vpi = bundle / 'fpga/ghdl-vpi/build/win-x64/lasecsimul_vpi.dll'; vpi.parent.mkdir(parents=True)
    shutil.copy2(a.experiment.parent / 'bounded.dll', vpi)
    shutil.copy2(a.experiment.parent / 'libghdlvpi.dll', vpi.parent / 'libghdlvpi.dll')
    ninja = build / 'build.ninja'; inputs[str(ninja)] = sha(ninja)
    section = ninja.read_text().split('build lasecsimul-core.exe:')[1].split('\nbuild ')[0]
    libraries = section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split()
    libraries = [str(build / value) if (build / value).is_file() else value for value in libraries]
    linker = Path(shutil.which('link', path=env['PATH'])); inputs[str(linker)] = sha(linker)
    run('link-main', [linker, '/nologo', '/machine:x64', '/INCREMENTAL:NO', '/subsystem:console', '/OUT:' + str(core), '/PDB:' + str(out / 'core.pdb'), '/IMPLIB:' + str(out / 'core.lib'), *objects, *libraries])
    for kind, file in (('core', core), ('vpi', vpi)):
        run('receipt-' + kind, [node, '-e', 'require(process.argv[1]).writeReceipt(process.argv[2],process.argv[3],process.argv[4]);', ROOT / 'scripts/fpga-runtime-pair.js', source_root, kind, file])
    artifacts = {str(file): sha(file) for file in (obj, core, vpi, vpi.parent / 'libghdlvpi.dll', Path(str(core) + '.fpga-pair.json'), Path(str(vpi) + '.fpga-pair.json'))}
    for file, digest in {**inputs, **protected, **artifacts}.items(): assert sha(file) == digest, file
    save(out / 'report.json', dict(passed=True, inputs=inputs, protected=protected, artifacts=artifacts, commands=commands,
                                  sourceRoot=str(source_root), extensionRoot=str(bundle.parent), core=str(core), vpi=str(vpi),
                                  realApplicationEntrypoint=True, privateCandidate=True, promoted=False, reusedObjects=84, compiledObjects=1, cleanBuild=False))
    print(json.dumps(dict(passed=True, core=str(core))))


if __name__ == '__main__': main()
