"""Freeze experiments, fresh Native replay and the final local runtime as text.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from native_packet_sdk import sha,save
from test_service_api import ROOT
from verify_snapshot_view_evidence import verify


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('root','parent','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();root=args.root.resolve();parent=args.parent.resolve()
    relative={'workspace-build':'build-v1','workspace-fast':'functional-fast-v1','workspace-diagnostic':'functional-diagnostic-v1',
        'workspace-controls':'controls-irq-v1','workspace-measure':'screen-v2','view-build':'shared-view-v2/native',
        'view-fast':'view-functional-fast-v1','view-diagnostic':'view-functional-diagnostic-v1','view-controls':'controls-view-v1',
        'view-measure':'view-screen-v1','fuzz-functional':'view-fuzz-functional-v1','native':'native rebuilt v9 with spaces',
        'main':'main-v1','ctest':'ctest-v1','profile-controls':'profile-controls-v1','parent-controls':'parent-profile-controls-v1',
        'bundle-controls':'bundle-controls-v1','acceptance':'acceptance-v1','rebuilt-measure':'rebuilt-measure-v1'}
    paths={name:root/folder/'report.json' for name,folder in relative.items()}
    paths['reference']=parent/'acceptance-v2/functional/report.json'
    acceptance=json.loads(paths['acceptance'].read_text());assert acceptance['passed']
    paths.update({name:Path(file) for name,file in acceptance['stages'].items()})
    reports={name:json.loads(file.read_text()) for name,file in paths.items()};assert all(report['passed'] for report in reports.values())
    payload={};files={};report_entries={}
    def add(name,data):
        data.decode('utf-8');assert b'\0' not in data
        if name in payload:assert payload[name]==data
        payload[name]=data;return name
    def file_entry(file,expected=None):
        path=Path(file);raw=path.read_bytes();digest=hashlib.sha256(raw).hexdigest()
        if expected:assert digest==expected,file
        kind='hex' if path.suffix=='.ram' else 'text'
        data=(raw.hex()+'\n').encode('ascii') if kind=='hex' else raw
        entry=add('data/'+digest+('.hex' if kind=='hex' else path.suffix),data)
        row=dict(entry=entry,kind=kind,sha256=digest)
        for key in (str(file),str(path.resolve())):
            if key in files:assert files[key]==row
            files[key]=row
        return entry
    for name,report in reports.items():
        report_entries[name]=add('reports/'+name+'.json',paths[name].read_bytes())
        for group in ('inputs','artifacts','generated','closures','reusedObjects'):
            for file,digest in report.get(group,{}).items():
                assert sha(file)==digest,(name,group,file)
                path=Path(file)
                if path.suffix in ('.json','.log','.ram'):
                    file_entry(file,digest)
        for row in report.get('commands',[]):
            if 'log' not in row:continue
            file=Path(row['log'])
            if not file.is_absolute():file=paths[name].parent/file
            entry=file_entry(file,row.get('logSha256'))
            # Preserve the command's original relative spelling as an alias.
            files[row['log']]=dict(files[str(file)])
    native=reports['native']
    for row in native['executions']:
        file=paths['native'].parent/'logs'/(row['name']+'.log')
        file_entry(file,row['stderrSha256'])
    source_names=('arm_snapshot_internal.h','arm_snapshot_cpu.c','arm_snapshot_controllers.c','arm_snapshot_state.c')
    for name in source_names:
        file=ROOT/'engine/cpu/tcg'/name;add('source/engine/cpu/tcg/'+name,file.read_bytes())
    tool_names=('probe_irq_workspace.py','probe_snapshot_view.py','probe_snapshot_view_fuzz.py','build_private_native.py',
        'test_snapshot_candidate_controls.py','measure_irq_workspace.py','native_snapshot_view_update.py',
        'publish_snapshot_view.py','verify_snapshot_view_evidence.py','test_snapshot_view_evidence.py',
        'measure_rebuilt_snapshot_view.py','run_checkpoint_cost.py','accept_unit_tb_runtime.py',
        'native_owned_bundle.py','native_owned_update.py','native_checkpoint_update.py','native_single_capture_update.py',
        'native_nvic_snapshot_update.py','native_cpu_numeric_update.py','native_unit_tb_update.py',
        'verify_native_owned_build.py','test_native_unit_tb_update.py','test_native_owned_bundle.py',
        'test_unit_tb_hint.py','test_unit_tb_guards.py','test_sam3x_session.py','test_io_admission_performance.py',
        'prepare_development_arm_runtime.py','prepare_development_f411_bundle.py','test_development_arm_editor.py')
    for name in tool_names:add('source/tools/'+name,Path(__file__).with_name(name).read_bytes())
    for name in ('workspace-build','view-build'):
        for file,digest in reports[name]['generated'].items():
            if Path(file).suffix in ('.c','.h','.inc'):file_entry(file,digest)
    profile=root/'relocated shared view bundle/update/owned-update.json';file_entry(profile)
    for file in profile.parent.rglob('*.json'):file_entry(file)
    args.output.mkdir(parents=True,exist_ok=False);archive=args.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as bundle:
        for name,data in sorted(payload.items()):bundle.writestr(name,data)
    save(args.output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={name:hashlib.sha256(data).hexdigest() for name,data in sorted(payload.items())},
        reports=report_entries,files=files,sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    result=verify(args.output);save(args.output/'verificacao-evidencia.json',result);print(json.dumps(result))


if __name__=='__main__':main()
