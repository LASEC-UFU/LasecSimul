"""Compare excluded VM services against an actual old cryptodev instance.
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
MESSAGE='VM balloon/cryptodev/stats services are unavailable in the LQEMU MCU library profile'
COMMANDS=[('query-balloon',None),('balloon',{'value':0}),('balloon',{'value':1}),('balloon',{'value':9223372036854775807}),
          ('query-cryptodev',None),('query-stats',{'target':'vm'}),('query-stats',{'target':'vcpu'}),
          ('query-stats',{'target':'cryptodev'}),('query-stats',{'target':'cryptodev','providers':[]}),
          ('query-stats',{'target':'cryptodev','providers':[{'provider':'cryptodev','names':[]}]}),
          ('query-stats-schemas',None),('query-stats-schemas',{'provider':'cryptodev'}),('query-stats-schemas',{'provider':'kvm'})]


def test(reference,candidate):
    runs=[]
    for label,exe in [('reference',reference),('candidate',candidate)]:
        common=[str(exe),'-M','stm32f405-simul','-S','-nodefaults','-display','none','-serial','null','-monitor','none']
        if label=='reference':common+=['-object','cryptodev-backend-builtin,id=probe']
        with socket.socket() as reservation:
            reservation.bind(('127.0.0.1',0));port=reservation.getsockname()[1]
        requests=[];replies=[]
        with tempfile.TemporaryFile() as log:
            process=subprocess.Popen(common+['-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off'],stdout=log,stderr=log)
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
                        before=command('query-named-block-nodes')['return']
                        for _ in range(2):
                            for name,args in COMMANDS:
                                reply=command(name,args)
                                if label=='candidate':
                                    if MESSAGE not in reply.get('error',{}).get('desc',''):raise ValueError('VM service not rejected: '+str(reply))
                                elif name in ('balloon','query-balloon'):
                                    if reply.get('error',{}).get('class')!='DeviceNotActive':raise ValueError('old balloon behavior changed')
                                elif name=='query-cryptodev':
                                    if len(reply.get('return',[]))!=1 or reply['return'][0]['id']!='probe':raise ValueError('old cryptodev instance missing')
                                elif name=='query-stats-schemas' and args=={'provider':'cryptodev'}:
                                    if not reply.get('return'):raise ValueError('old crypto stats schema missing')
                                elif name=='query-stats' and args=={'target':'cryptodev'}:
                                    stats=reply.get('return',[])
                                    if len(stats)!=1 or stats[0].get('qom-path')!='/objects/probe' or len(stats[0]['stats'])!=4:
                                        raise ValueError('old crypto counters missing')
                                elif 'error' in reply:raise ValueError('invalid baseline request: '+str(reply))
                        after=command('query-named-block-nodes')['return']
                        if before!=after:raise ValueError('service refusal changed block nodes')
                        if command('query-status')['return']['status']!='prelaunch':raise ValueError('CPU state changed')
                        command('quit')
                if process.wait(timeout=10):raise ValueError('unsuccessful process exit')
            finally:
                if process.poll() is None:process.terminate();process.wait(timeout=5)
            log.seek(0);output=log.read().decode(errors='replace')
        cli=None
        if label=='candidate':
            result=subprocess.run(common+['-object','cryptodev-backend-builtin,id=probe'],capture_output=True,text=True,timeout=10)
            if result.returncode==0 or 'invalid object type: cryptodev-backend-builtin' not in result.stderr:raise ValueError('crypto object admitted')
            cli={'returncode':result.returncode,'stderr':result.stderr}
        runs.append({'producer':label,'exeSha256':sha(exe),'dllSha256':sha(exe.with_name('lqemu-arm.dll')),
                     'requests':requests,'replies':replies,'nodesBefore':before,'nodesAfter':after,'output':output,'cryptoStartup':cli})
    return {'passed':True,'fixtureSha256':sha(Path(__file__)),'runs':runs,
            'scope':'26 actual QMP refusals; previous real crypto instance/schema, inactive balloon, unchanged block/CPU state and denied crypto startup; not crypto primitive validation'}


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('reference','candidate','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    args.output.write_text(json.dumps(test(args.reference.resolve(),args.candidate.resolve()),indent=2)+'\n')
