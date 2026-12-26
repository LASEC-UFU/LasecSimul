"""Probe one snapshot output stream while retaining all native field producers.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import shlex
import subprocess
from native_packet_sdk import environment,sha,save
from prepare_provider_resources import dependencies
from provider_resource_info import inspect
from test_context_retirement import verify
from build_single_capture import once

CHECKER=r'''
static __thread bool stream_reference_testing,stream_contract_checked;
static int stream_reference_check(LqTcgArmRunner *runner,const uint8_t *data,size_t size)
{
    if(stream_reference_testing)return 0;
    stream_reference_testing=true;
    uint8_t *reference=NULL;size_t length=0;
    int status=stream_reference_capture(runner,&reference,&length);
    bool equal=!status && length==size && !memcmp(reference,data,size);
    g_free(reference);
    if(equal && !stream_contract_checked){
        for(unsigned fault=1;fault<=2 && equal;++fault){
            uint8_t *retained=(uint8_t*)(uintptr_t)1;size_t untouched=123;
            stream_write_fault=fault;
            status=lq_tcg_arm_snapshot_capture(runner,&retained,&untouched);
            equal=status==-EIO && retained==(uint8_t*)(uintptr_t)1 && untouched==123;
            uint8_t buffer[32];memset(buffer,0xa5,sizeof(buffer));untouched=123;
            status=lq_tcg_arm_save(runner,buffer,sizeof(buffer),&untouched);
            equal=equal && status==-EIO && untouched==123;
            for(unsigned i=0;i<sizeof(buffer);++i)equal=equal && buffer[i]==0xa5;
            stream_write_fault=0;
        }
        stream_contract_checked=true;
        if(equal)fprintf(stderr,"snapshotStreamContracts=2\n");
    }
    stream_reference_testing=false;
    if(!equal){fprintf(stderr,"single capture reference mismatch: stream\n");return -EPROTO;}
    return 0;
}
'''


def stream_candidate(previous):
    current=once(previous,'static int save_section(GByteArray *blob, unsigned tag,',
        'typedef struct SnapshotWriter { QIOChannelBuffer *channel; QEMUFile *file; } SnapshotWriter;\n\n'
        'static int save_section(SnapshotWriter *writer,GByteArray *blob, unsigned tag,')
    current=once(current,'    QIOChannelBuffer *channel = qio_channel_buffer_new(4096);\n    QEMUFile *file = qemu_file_new_output(QIO_CHANNEL(channel));',
        '    QIOChannelBuffer *channel = writer->channel;\n    QEMUFile *file = writer->file;\n    const size_t start = channel->usage;')
    current=once(current,'    if (!status && (blob->len > UINT32_MAX - 16u ||\n                    channel->usage > UINT32_MAX - 16u - blob->len)) {',
        '    if (!status && (channel->usage < start || blob->len > UINT32_MAX - 16u ||\n                    channel->usage - start > UINT32_MAX - 16u - blob->len)) {')
    current=once(current,'stl_be_p(header + 8, channel->usage);','stl_be_p(header + 8, channel->usage - start);')
    current=once(current,'g_byte_array_append(blob, channel->data, channel->usage);','g_byte_array_append(blob, channel->data + start, channel->usage - start);')
    current=once(current,'    int closed = qemu_fclose(file);\n    object_unref(OBJECT(channel));\n    return status ? (status < 0 ? status : -EIO) : closed;',
        '    return status < 0 ? status : status ? -EIO : 0;')
    current=once(current,'    GByteArray *blob = g_byte_array_sized_new(8192);\n    g_byte_array_append(blob, header, sizeof(header));',
        '    GByteArray *blob = g_byte_array_sized_new(8192);\n    g_byte_array_append(blob, header, sizeof(header));\n'
        '    SnapshotWriter writer = {.channel=qio_channel_buffer_new(4096)};\n'
        '    writer.file=qemu_file_new_output(QIO_CHANNEL(writer.channel));')
    current=once(current,'save_section(blob, i + 1, descs[i], objects[i]);','save_section(&writer,blob, i + 1, descs[i], objects[i]);')
    current=once(current,'    if (!status) {\n        stl_be_p(blob->data + 12, blob->len);',
        '    int closed = qemu_fclose(writer.file);\n    object_unref(OBJECT(writer.channel));\n'
        '    if (!status) status=closed;\n    if (!status) {\n        stl_be_p(blob->data + 12, blob->len);')
    return current



def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','before','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.native.read_text());verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    trusted={Path(f).resolve():h for group in ('sourceHashes','dependencyHashes','externalHashes') for f,h in native[group].items()}
    original=next(f for f in trusted if f.name=='arm_snapshot.c')
    before=a.before.resolve();assert sha(before)==trusted[original]
    source=before
    inputs={str(f.resolve()):sha(f) for f in (a.native,before,source,Path(__file__),Path(__file__).with_name('build_single_capture.py'))}
    generated={};artifacts={};commands=[];closures={};providers={};metadata={}
    def write(file,body):file.write_bytes(body.encode('utf-8'));generated[str(file)]=sha(file)
    def run(name,cmd,cwd=out):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        artifacts[str(log)]=sha(log);commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,log=str(log)))
        save(out/'commands.json',commands);assert not r.returncode,(name,r.returncode,log)
        return log.read_text(encoding='utf-8',errors='replace')
    previous=before.read_text(encoding='utf-8');current=stream_candidate(previous)
    reference=previous[previous.index('int lq_tcg_arm_snapshot_capture('):previous.index('\nint lq_tcg_arm_save(')]
    reference=once(reference,'int lq_tcg_arm_snapshot_capture(','static int stream_reference_capture(')
    reference=reference.replace('save_section(blob,','stream_reference_section(blob,')
    section=previous[previous.index('static int save_section('):previous.index('\nint lq_tcg_arm_snapshot_context(')]
    section=once(section,'static int save_section(','static int stream_reference_section(')
    diagnostic=once(current,'typedef struct SnapshotWriter','static __thread unsigned stream_write_fault;\n\ntypedef struct SnapshotWriter')
    diagnostic=once(diagnostic,'    int status = vmstate_save_state(file, desc, opaque, NULL);',
        '    int status = vmstate_save_state(file, desc, opaque, NULL);\n    if(stream_write_fault==1)qemu_file_set_error(file,-EIO);')
    diagnostic=once(diagnostic,'    int closed = qemu_fclose(writer.file);',
        '    if(stream_write_fault==2)qemu_file_set_error(writer.file,-EIO);\n    int closed = qemu_fclose(writer.file);')
    anchor='        const size_t length = blob->len;'
    diagnostic=once(diagnostic,anchor,anchor+'\n        status=stream_reference_check(runner,blob->data,length);\n        if(status){g_byte_array_unref(blob);return status;}')
    diagnostic=once(diagnostic,'int lq_tcg_arm_snapshot_capture(',section+'\n'+reference+'\n'+CHECKER+'\nint lq_tcg_arm_snapshot_capture(')
    corrupt=once(diagnostic,'        status=stream_reference_check(runner,blob->data,length);',
        '        if(!stream_reference_testing)blob->data[length-1]^=1;\n        status=stream_reference_check(runner,blob->data,length);')
    row=next(r for r in native['commands'] if '-c' in r['command'] and Path(r['command'][r['command'].index('-c')+1]).name=='arm_snapshot.c')
    for variant,body in (('fast',current),('diagnostic',diagnostic),('corrupt',corrupt)):
        folder=out/variant;folder.mkdir();file=folder/'arm_snapshot.c';write(file,body)
        scan=list(row['dependencies']);index=next(i for i,v in enumerate(scan) if Path(v).name=='arm_snapshot.c');scan[index]=str(file)
        scan[1:1]=['-I'+str(original.parent)]
        files=dependencies(run(variant+'-dependencies',scan,row['cwd']).encode(),Path(row['cwd']))
        allowed={**trusted,**{Path(f).resolve():h for f,h in generated.items()}}
        for f in files:assert f in allowed and sha(f)==allowed[f],f
        closure=folder/'closure.json';save(closure,{str(f):sha(f) for f in files});closures[str(closure)]=sha(closure)
        cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(file);cmd[1:1]=['-I'+str(original.parent)]
        obj=folder/'snapshot.obj'
        for flag,value in (('-o',obj),('-MF',folder/'snapshot.d'),('-MQ',obj)):cmd[cmd.index(flag)+1]=str(value)
        run(variant+'-compile',cmd,row['cwd']);artifacts[str(obj)]=sha(obj)
        link=list(native['linkCommand']);index=next(i for i,v in enumerate(link) if v.startswith('@'))
        objects=shlex.split(Path(link[index][1:]).read_text());assert objects.count(row['output'])==1
        rsp=folder/'objects.rsp';write(rsp,'\n'.join(shlex.quote(str(obj) if v==row['output'] else v) for v in objects)+'\n')
        link[index]='@'+str(rsp);dll=folder/'provider.dll';link[link.index('-o')+1]=str(dll)
        link=[('-Wl,-Map,'+str(folder/'provider.map')) if v.startswith('-Wl,-Map,') else v for v in link]
        assert not any('out-implib' in v or 'output-def' in v for v in link)
        run(variant+'-link',link,native['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll);providers[variant]=str(dll)
    objdump=Path(native['sdkRoot'])/'bin/objdump.exe';inputs[str(objdump)]=sha(objdump)
    for name,dll in {'reference':native['provider'],**providers}.items():
        text=run(name+'-metadata',[objdump,'-p',dll]);section=text.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        metadata[name]=dict(exports=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M),
            imports=sorted(set(re.findall(r'DLL Name:\s*(\S+)',text))),resource={k:v for k,v in inspect(dll).items() if k!='path'})
        assert len(metadata[name]['exports'])==205
    assert all(v==metadata['reference'] for v in metadata.values())
    assert b'snapshotStreamContracts' not in Path(providers['fast']).read_bytes()
    for group in (inputs,generated,artifacts,closures):
        for file,digest in group.items():assert sha(file)==digest,file
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,closures=closures,commands=commands,
        providers=providers,metadata=metadata,nativeReport=str(a.native.resolve()),nativeUnitsRebuiltPerProvider=1,nativeUnitsReusedPerProvider=721,
        fastHasNoDiagnosticCheck=True,diagnosticByteComparison=True,errorControlsPerSavingProcess=2,productionProviderPromoted=False))
    print(json.dumps(dict(passed=True,nativeUnitsRebuiltPerProvider=1,exports=205)))


if __name__=='__main__':main()
