"""Execute the bound configure probe without importing packet bytecode caches.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import types


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('packet','source-root','sdk-root','python','output'):
        p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--jobs',type=int,required=True)
    a = p.parse_args()
    root = a.packet.resolve()
    raw = (root/'recipe.json').read_bytes()
    assert hashlib.sha256(raw).hexdigest()==(root/'recipe.sha256').read_text().strip()
    recipe = json.loads(raw)
    assert recipe['version'] in (7,8) and 1<=a.jobs<=2
    config = recipe['configuration']
    for name,filename,digest in (
        ('native_packet_sdk','replay.py',recipe['replaySha256']),
        ('native_configuration_graph','native_configuration_graph.py',config['tools']['native_configuration_graph.py'])):
        path = root/filename
        data = path.read_bytes()
        assert hashlib.sha256(data).hexdigest()==digest,(name,'fingerprint changed')
        module = types.ModuleType(name)
        module.__file__ = str(path)
        sys.modules[name] = module
        exec(compile(data,str(path),'exec'),module.__dict__)
    probe = root/'probe_native_configuration.py'
    raw = probe.read_bytes()
    assert hashlib.sha256(raw).hexdigest()==config['tools'][probe.name]
    sys.argv = [str(probe),'--packet',str(root),'--sdk-root',str(a.sdk_root),'--python',str(a.python),
        '--source-root',str(a.source_root),'--configuration-profile',str(root/'configuration-profile.json'),
        '--output',str(a.output),'--jobs',str(a.jobs)]
    exec(compile(raw,str(probe),'exec'),dict(__name__='__main__',__file__=str(probe)))


if __name__=='__main__':
    main()
