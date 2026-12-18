"""Compare real empty PCI enumeration and retained virtio rejection.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import socket
import subprocess
import tempfile
import time

sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()


def test(reference,candidate):
    runs=[]
    for label,exe in [('reference',reference),('candidate',candidate)]:
        with socket.socket() as reservation:
            reservation.bind(('127.0.0.1',0));port=reservation.getsockname()[1]
        requests=[];replies=[]
        with tempfile.TemporaryFile() as log:
            process=subprocess.Popen([str(exe),'-M','stm32f405-simul','-S','-nodefaults','-display','none','-serial','null',
                                      '-monitor','none','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off'],stdout=log,stderr=log)
            try:
                deadline=time.monotonic()+10
                while True:
                    try: connection=socket.create_connection(('127.0.0.1',port),timeout=2);break
                    except OSError:
                        if process.poll() is not None or time.monotonic()>deadline:raise
                        time.sleep(.02)
                with connection:
                    connection.settimeout(5)
                    with connection.makefile('rb') as reader:
                        if 'QMP' not in json.loads(reader.readline()):raise ValueError('missing greeting')
                        def command(name,args=None):
                            request={'execute':name,'id':len(requests)}
                            if args is not None:request['arguments']=args
                            requests.append(request);connection.sendall((json.dumps(request)+'\n').encode())
                            while True:
                                row=json.loads(reader.readline())
                                if row.get('id')==request['id']:replies.append(row);return row
                        command('qmp_capabilities')
                        for _ in range(3):
                            if command('query-pci').get('return')!=[]:raise ValueError('nonempty or rejected PCI topology')
                            for name,args in [('x-query-virtio',None),('x-query-virtio-status',{'path':'/no-such-device'}),
                                ('x-query-virtio-vhost-queue-status',{'path':'/no-such-device','queue':65535}),
                                ('x-query-virtio-queue-status',{'path':'/no-such-device','queue':0}),
                                ('x-query-virtio-queue-element',{'path':'/no-such-device','queue':0,'index':65535})]:
                                if 'Virtio is disabled' not in command(name,args).get('error',{}).get('desc',''):
                                    raise ValueError('virtio unsupported boundary changed')
                        if command('query-status')['return']['status']!='prelaunch':raise ValueError('startup state changed')
                        command('quit')
                if process.wait(timeout=10):raise ValueError('unsuccessful process exit')
            finally:
                if process.poll() is None:process.terminate();process.wait(timeout=5)
            log.seek(0);output=log.read().decode(errors='replace')
        runs.append({'producer':label,'exeSha256':sha(exe),'dllSha256':sha(exe.with_name('lqemu-arm.dll')),
                     'requests':requests,'replies':replies,'output':output})
    return {'passed':True,'fixtureSha256':sha(Path(__file__)),'runs':runs,
            'scope':'empty PCI enumeration and 15 virtio QMP refusals in each producer; not PCI/virtio device support'}


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('reference','candidate','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    args.output.write_text(json.dumps(test(args.reference.resolve(),args.candidate.resolve()),indent=2)+'\n')
