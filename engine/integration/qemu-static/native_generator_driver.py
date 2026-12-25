"""Isolated Python runner for bound QAPI/trace generators, with read/write audit.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import gc
import hashlib
import io
import json
import os
from pathlib import Path
import runpy
import sys


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source', type=Path, required=True)
    p.add_argument('--report', type=Path, required=True)
    p.add_argument('--script', required=True)
    p.add_argument('--output-file', type=Path, action='append', default=[])
    p.add_argument('--capture', type=Path)
    p.add_argument('--decoder-order-sha256')
    p.add_argument('arguments', nargs=argparse.REMAINDER)
    a = p.parse_args()
    source = a.source.resolve()
    decoder_policy_sha256,order_function = None,None
    decoder_graphs = []
    if a.decoder_order_sha256:
        module = Path(__file__).resolve().with_name('native_decoder_order.py')
        raw = module.read_bytes()
        decoder_policy_sha256 = hashlib.sha256(raw).hexdigest()
        assert decoder_policy_sha256==a.decoder_order_sha256,'decoder policy fingerprint changed'
        namespace = dict(__name__='bound_decoder_order',__file__=str(module))
        exec(compile(raw,str(module),'exec'),namespace)
        order_function = namespace['stable_order']
    prefix = Path(sys.base_prefix).resolve()
    script = Path(a.script).resolve()
    assert script.is_relative_to(source/'native/src-module/scripts') or script.is_relative_to(source/'native/src-module/subprojects/keycodemapdb/tools')
    assert a.report.resolve().is_relative_to(source.parent) and not a.report.resolve().is_relative_to(source)
    output_files = {path.resolve() for path in a.output_file}
    assert all(path.is_relative_to(source/'native/out-module') for path in output_files)
    output_roots = () if output_files else (source/'native/out-module/qapi', source/'native/out-module/trace')
    writable = lambda path: path in output_files or any(path.is_relative_to(root) for root in output_roots)
    reads, writes, denied = set(), set(), []
    enabled = True

    def audit(event, args):
        if not enabled:
            return
        if event in ('subprocess.Popen', 'os.system', 'os.exec', 'socket.__new__'):
            denied.append(dict(event=event))
            raise PermissionError('GENERATOR_PROCESS_OR_NETWORK_DENIED')
        if event != 'open' or not args or not isinstance(args[0], (str, bytes, os.PathLike)):
            return
        path = Path(os.fsdecode(args[0])).resolve()
        mode = args[1]
        flags = args[2]
        write = (isinstance(mode, str) and any(c in mode for c in 'wax+')) or bool(flags & (os.O_WRONLY | os.O_RDWR | os.O_CREAT | os.O_TRUNC | os.O_APPEND))
        if write:
            if not writable(path):
                denied.append(dict(event=event, path=str(path), operation='write'))
                raise PermissionError('GENERATOR_WRITE_ESCAPE')
            writes.add(path)
        else:
            if not path.is_relative_to(source) and not path.is_relative_to(prefix):
                denied.append(dict(event=event, path=str(path), operation='read'))
                raise PermissionError('GENERATOR_READ_ESCAPE')
            reads.add(path)

    # The accepted generators ran under MSYS Python. Its relative filenames
    # use POSIX separators, including filenames embedded in trace headers.
    original_relpath = os.path.relpath
    os.path.relpath = lambda *args, **kwargs: original_relpath(*args, **kwargs).replace('\\', '/')
    sys.path.insert(0, str(source/'native/src-module/scripts'))
    arguments = a.arguments[1:] if a.arguments[:1] == ['--'] else a.arguments
    sys.argv = [str(script), *arguments]
    sys.addaudithook(audit)
    status, error = 0, None
    original_stdout, capture = sys.stdout, None
    try:
        if a.capture:
            assert a.capture.resolve() in output_files
            capture = open(a.capture, 'w', encoding='utf-8')
            sys.stdout = capture
        try:
            if order_function:
                assert script==source/'native/src-module/scripts/decodetree.py' and len(output_files)==1
                namespace = runpy.run_path(str(script),run_name='bound_decoder',init_globals={'exit':sys.exit,'quit':sys.exit})
                globals_ = namespace['main'].__globals__

                def ordered(self):
                    return order_function(self.graph,globals_['CycleError'],decoder_graphs)

                globals_['TopologicalSorter'].static_order = ordered
                namespace['main']()
            else:
                runpy.run_path(str(script), run_name='__main__', init_globals={'exit':sys.exit, 'quit':sys.exit})
        except SystemExit as exc:
            status = exc.code if isinstance(exc.code, int) else 1 if exc.code else 0
    except BaseException as exc:
        status = 1
        error = dict(type=type(exc).__name__, message=str(exc))
    finally:
        if capture:
            capture.flush()
            capture.close()
            sys.stdout = original_stdout
        enabled = False
    # tracetool keeps its output stream alive in module state until process
    # exit. Record the completed bytes, rather than a partially flushed file.
    flushed = 0
    for stream in gc.get_objects():
        if isinstance(stream, io.IOBase) and not stream.closed and stream.writable() and isinstance(getattr(stream, 'name', None), str):
            path = Path(stream.name).resolve()
            if writable(path):
                stream.flush()
                flushed += 1
    modules = {}
    for name, module in list(sys.modules.items()):
        origin = getattr(getattr(module, '__spec__', None), 'origin', None)
        file = getattr(module, '__file__', None)
        if file and Path(file).is_file():
            path = Path(file).resolve()
            if path.is_relative_to(prefix) or path.is_relative_to(source):
                reads.add(path)
            elif path != Path(__file__).resolve():
                status = 1
                denied.append(dict(event='module-origin', path=str(path)))
        if origin in ('built-in', 'frozen'):
            modules[name] = origin
    runtime = {Path(sys.executable).resolve(), prefix/('python%d%d.dll' % sys.version_info[:2])}
    runtime.update(path for path in reads if path.is_relative_to(prefix) and path.is_file())
    assert all(path.is_file() for path in runtime)
    sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
    report = dict(passed=status == 0 and not denied, returncode=status, error=error, denied=denied,
        sourceReads={str(path): sha(path) for path in sorted(reads) if path.is_relative_to(source) and path.is_file()},
        sourceWrites={str(path): sha(path) for path in sorted(writes) if path.is_file()},
        runtimeFiles={path.relative_to(prefix).as_posix(): sha(path) for path in sorted(runtime)},
        pythonPrefix=str(prefix), pythonExecutable=str(Path(sys.executable).resolve()), pythonVersion=list(sys.version_info[:3]),
        outputStreamsFlushed=flushed,
        frozenAndBuiltinModules=modules, relativePathStyle='posix', isolated=bool(sys.flags.isolated), siteDisabled=bool(sys.flags.no_site),
        siteExitAliasesProvided=True,
        decoderOrderPolicy='sorted-ready-layers-v1' if order_function else None,
        decoderPolicySha256=decoder_policy_sha256,decoderGraphs=decoder_graphs,
        syscallClosureProved=False)
    a.report.parent.mkdir(parents=True, exist_ok=True)
    a.report.write_bytes((json.dumps(report, indent=2)+'\n').encode())
    if not report['passed']:
        print(json.dumps(dict(passed=False, error=error, denied=denied)), file=sys.stderr)
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
