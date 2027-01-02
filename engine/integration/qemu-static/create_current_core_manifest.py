"""Seal the current MSVC/Ninja Multi-Config production Core graph for a local benchmark.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    build = args.build.resolve()
    cache = build / 'CMakeCache.txt'
    assert cache.is_file() and 'CMAKE_GENERATOR:INTERNAL=Ninja Multi-Config' in cache.read_text(errors='replace')
    compile_db = build / 'compile_commands.json'
    assert compile_db.is_file()
    main_exe = build / 'Release/lasecsimul-core.exe'
    checked_lib = build / 'Release/lqemu_checked_host.lib'
    assert main_exe.is_file() and checked_lib.is_file()
    objects = sorted((build / 'CMakeFiles/lasecsimul-core.dir/Release').rglob('*.obj'))
    assert len(objects) == 85, f'unexpected production object count: {len(objects)}'

    ninja = None
    for row in cache.read_text(errors='replace').splitlines():
        if row.startswith('CMAKE_MAKE_PROGRAM:FILEPATH='):
            ninja = Path(row.split('=', 1)[1])
            break
    assert ninja and ninja.is_file()
    deps = subprocess.run([str(ninja), '-C', str(build), '-t', 'deps',
                           *[str(obj.relative_to(build)) for obj in objects]],
                          check=True, capture_output=True, text=True).stdout
    closure = {compile_db.resolve(), cache.resolve(), (build / 'build.ninja').resolve()}
    for line in deps.splitlines():
        value = line.strip()
        if not value or value.startswith('#deps '):
            continue
        if ': #deps ' in value or value.endswith(':'):
            continue
        path = Path(value)
        if not path.is_absolute():
            path = build / path
        path = path.resolve()
        assert path.is_file(), f'missing compiler dependency: {path}'
        closure.add(path)

    protected_paths = [*objects, checked_lib]
    artifact_paths = [main_exe]
    inputs = {str(path): sha(path) for path in sorted(closure)}
    protected = {str(path.resolve()): sha(path) for path in protected_paths}
    artifacts = {str(path.resolve()): sha(path) for path in artifact_paths}
    compiler = next(Path(line.split('=', 1)[1]) for line in cache.read_text(errors='replace').splitlines()
                    if line.startswith('CMAKE_CXX_COMPILER:FILEPATH='))
    inputs[str(compiler.resolve())] = sha(compiler)
    report = dict(passed=True, productionMain=True, cleanBuild=False,
                  core=str(main_exe.resolve()), build=str(build), inputs=inputs,
                  protected=protected, artifacts=artifacts,
                  productionObjects=len(objects), checkedHostLibrary=str(checked_lib.resolve()),
                  fullAuditComplete=False)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(dict(passed=True, objects=len(objects), dependencies=len(closure),
                          report=str(args.output.resolve()))))


if __name__ == '__main__':
    main()
