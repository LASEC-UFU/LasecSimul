"""Actual CXL QMP rejection and retained MCU control across producers.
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


def commands(extended):
    common={'path':'/machine/no-such-cxl'}
    media={**common,'log':'informational','flags':0,'dpa':0,'descriptor':0,'type':0,'transaction-type':0}
    dram=dict(media)
    module={**common,'log':'warning','flags':0,'type':0,'health-status':0,'media-status':0,'additional-status':0,
            'life-used':0,'temperature':-32768,'dirty-shutdown-count':0,'corrected-volatile-error-count':0,'corrected-persistent-error-count':0}
    add={**common,'host-id':0,'selection-policy':'free','region':0,'extents':[]}
    release={**common,'host-id':0,'removal-policy':'tag-based','region':0,'extents':[]}
    if extended:
        media.update({'channel':255,'rank':255,'device':4294967295,'component-id':'not-a-component'})
        dram.update({'channel':255,'rank':255,'nibble-mask':4294967295,'bank-group':255,'bank':255,
                     'row':4294967295,'column':65535,'correction-mask':[0,18446744073709551615]})
        add['tag']='not-a-tag'
        release.update({'tag':'not-a-tag','forced-removal':True,'sanitize-on-release':True})
    return [('cxl-inject-general-media-event',media),('cxl-inject-dram-event',dram),('cxl-inject-memory-module-event',module),
            ('cxl-inject-poison',{**common,'start':0,'length':4096}),('cxl-inject-uncorrectable-errors',{**common,'errors':[]}),
            ('cxl-inject-correctable-error',{**common,'type':'cache-data-ecc'}),('cxl-add-dynamic-capacity',add),('cxl-release-dynamic-capacity',release)]


def test(reference,candidate):
    runs=[]
    for label,exe in [('reference',reference),('candidate',candidate)]:
        common=[str(exe),'-M','stm32f405-simul','-S','-nodefaults','-display','none','-serial','null','-monitor','none']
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
                        if 'QMP' not in json.loads(reader.readline()):raise ValueError('missing QMP greeting')
                        def command(name,args=None):
                            request={'execute':name,'id':len(requests)}
                            if args is not None:request['arguments']=args
                            requests.append(request);connection.sendall((json.dumps(request)+'\n').encode())
                            while True:
                                row=json.loads(reader.readline())
                                if row.get('id')==request['id']:replies.append(row);return row
                        command('qmp_capabilities')
                        before=command('query-named-block-nodes')['return']
                        for extended in (False,True):
                            for index,(name,args) in enumerate(commands(extended)):
                                reply=command(name,args)
                                if label=='candidate':
                                    if 'CXL is unavailable in the LQEMU MCU library profile' not in reply.get('error',{}).get('desc',''):
                                        raise ValueError('CXL operation did not reject: '+str(reply))
                                elif index<3:
                                    if reply.get('return')!={}:raise ValueError('baseline no-op behavior changed')
                                elif 'CXL Type 3 support is not compiled in' not in reply.get('error',{}).get('desc',''):
                                    raise ValueError('baseline CXL behavior changed')
                        after=command('query-named-block-nodes')['return']
                        if before!=after:raise ValueError('CXL commands changed block nodes')
                        for name in ('cont','stop'):
                            if command(name).get('return')!={}:raise ValueError('MCU control failed')
                        if command('query-status')['return']['status']!='paused':raise ValueError('MCU no longer paused')
                        command('quit')
                if process.wait(timeout=10):raise ValueError('unsuccessful process exit')
            finally:
                if process.poll() is None:process.terminate();process.wait(timeout=5)
            log.seek(0);output=log.read().decode(errors='replace')
        cli=None
        if label=='candidate':
            result=subprocess.run(common+['-smbios','type=0'],capture_output=True,text=True,timeout=10)
            if result.returncode==0 or 'SMBIOS is unavailable' not in result.stderr:raise ValueError('SMBIOS startup not rejected')
            cli={'returncode':result.returncode,'stderr':result.stderr}
        runs.append({'producer':label,'exeSha256':sha(exe),'dllSha256':sha(exe.with_name('lqemu-arm.dll')),
                     'requests':requests,'replies':replies,'nodesBefore':before,'nodesAfter':after,'output':output,'smbios':cli})
    return {'passed':True,'fixtureSha256':sha(Path(__file__)),'runs':runs,
            'scope':'16 CXL operations per producer, explicit candidate SMBIOS rejection and retained MCU QMP control; not CXL device support'}


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('reference','candidate','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    args.output.write_text(json.dumps(test(args.reference.resolve(),args.candidate.resolve()),indent=2)+'\n')
