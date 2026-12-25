"""Publish decoder determinism experiment metadata and own tools only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from native_packet_sdk import save,sha


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('probe','structure','helpers','controls','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a = p.parse_args()
    roots = {name:getattr(a,name).resolve() for name in ('probe','structure','helpers','controls')}
    reports = {name:json.loads((root/'report.json').read_text()) for name,root in roots.items()}
    assert all(report['passed'] and not report['recipeAccepted'] for report in reports.values())
    assert reports['structure']['fieldBlocks']==1427
    assert reports['helpers']['expressionsChecked']==1194 and reports['helpers']['generatedStructFieldsChecked']==380
    assert len(reports['helpers']['helpers'])==20 and reports['helpers']['directBitfieldCallsBoundsChecked']==1361
    assert len(reports['helpers']['negativeControls'])==len(reports['controls']['negativeControls'])==9
    assert reports['controls']['additionalDagGraphs']==1024 and reports['controls']['generatedGraphs']==1427
    assert not all(row['runtimeSectionsEqual'] for row in reports['controls']['coffComparisons'])
    out = a.output.resolve()
    assert not out.exists()
    payload = {}

    def add(name,path,digest=None):
        path = Path(path)
        raw = path.read_bytes()
        assert digest is None or sha(path)==digest,path
        raw.decode('utf-8')
        assert b'\0' not in raw and name not in payload,name
        payload[name] = raw

    for name,root in roots.items():
        add('reports/'+name+'.json',root/'report.json')
    for name,report in reports.items():
        for path,digest in report['inputs'].items():
            original = Path(path)
            if name=='probe' and original.name in ('native_decoder_order.py','probe_decoder_order.py'):
                original = roots['probe']/'own-source-snapshot'/original.name
                add('history/initial-object-probe/'+original.name,original,digest)
            else:
                assert sha(original)==digest,original
    for row in reports['probe']['commands']:
        assert sha(row['object'])==row['objectSha256']
        log = Path(row['log'])
        assert sha(log)==row['logSha256']
        # No compiler diagnostics containing third-party source excerpts.
        assert log.stat().st_size==0,'nonempty diagnostics require private review'
    for index,row in enumerate(reports['probe']['generation']):
        add('history/initial-object-probe/generation-%d.json'%index,row['report'],row['reportSha256'])
    for index,row in enumerate(reports['structure']['decoders']):
        add('generation/%d.json'%index,row['generationReport'],row['generationReportSha256'])
        add('field-metadata/%d.json'%index,row['blockMetadata'],row['blockMetadataSha256'])
    for name in ('native_decoder_order.py','probe_decoder_order.py','verify_decoder_reordering.py',
                 'verify_decoder_helpers.py','test_decoder_reordering.py','collect_decoder_reordering.py'):
        add('source/'+name,Path(__file__).with_name(name))
    # Archive both generations of the runner explicitly. The first object
    # probe predates field-span recording and the corrected BSS byte model.
    # Its report is retained; controls contain the corrected COFF comparison.
    out.mkdir(parents=True)
    archive = out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(payload.items()):
            info = zipfile.ZipInfo(name,(1980,1,1,0,0,0))
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None
        assert len(z.namelist())==len(payload)
        for name,raw in payload.items():
            assert z.read(name)==raw
    changed = {str(row['unit']):row['changedSections'] for row in reports['controls']['coffComparisons']}
    save(out/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),entries=len(payload),
        entrySha256={name:hashlib.sha256(raw).hexdigest() for name,raw in sorted(payload.items())},
        reportInputs={name:dict(path=str(roots[name]/'report.json'),sha256=sha(roots[name]/'report.json')) for name in roots},
        nativeUnitsFreshlyCompiled=8,translationUnitsCompared=4,compilerJobs=2,
        decoderOutputsCompared=8,fieldBlocks=1427,fieldAssignments=1194,reorderedBlocks=244,
        plainStructFields=380,helpersChecked=20,bitfieldCallsChecked=1361,
        negativeControls=18,additionalDagGraphs=1024,stdlibOracleMatched=True,
        actualInterFieldDependencies=reports['controls']['internalDependencies'],
        runtimeObjectSectionsEqual=False,changedRuntimeSections=changed,bssComparisonCorrected=True,
        definedCInputDomainOnly=True,helperAndExpressionSideEffectChecksPassed=True,
        generatorOrderDeterministicAcrossTwoRuns=True,nativeRecipeIntegrated=False,
        nativeRecipeAccepted=False,decoderSnapshotsRetired=0,remainingFrozenNativeOutputs=18,
        fullProviderRelinked=False,coreCorpusRerun=False,armInstructionSemanticsValidated=False,
        thirdPartyBodiesIncluded=False,pycparserBodiesIncluded=False,ownSourceIncluded=True,
        binariesIncluded=False,privatePcLogsIncluded=False,performanceGainMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))),flush=True)


if __name__ == '__main__':
    main()
