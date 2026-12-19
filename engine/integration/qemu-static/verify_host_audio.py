"""Bind host-audio exclusions and runtime requests to the same producer.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import subprocess
from stage_mcu_profile import sha
from test_host_audio import MESSAGE

REMOVED = {'audio/audio.c', 'audio/audio_win_int.c', 'audio/dsoundaudio.c',
           'audio/mixeng.c', 'audio/noaudio.c', 'audio/wavaudio.c',
           'audio/wavcapture.c', 'hw/audio/soundhw.c', 'replay/replay-audio.c'}
FRONTIER = {'audio_parse_option', 'audio_define', 'audio_define_default',
            'audio_state_by_name', 'audio_get_id', 'qmp_query_audiodevs',
            'audio_help', 'show_valid_soundhw', 'select_soundhw',
            'audio_create_default_audiodevs', 'audio_init_audiodevs',
            'audio_cleanup', 'soundhw_init'}
PRIVATE = {'AUD_open_in', 'AUD_open_out', 'AUD_read', 'AUD_write',
           'AUD_register_card', 'AUD_add_capture', 'wav_start_capture',
           'audio_sample_to_uint64', 'audio_sample_from_uint64',
           'replay_audio_in', 'replay_audio_out', 'pci_register_soundhw',
           'deprecated_register_soundhw'}


def verify(args, inventory, identity):
    reference = args.host_audio_reference_dir
    baseline = json.loads(args.host_audio_reference_acceptance.read_text())
    if not baseline['passed']:
        raise ValueError('host-audio baseline not accepted')
    for name, key in [('qemu-system-arm.exe', 'exeSha256'), ('lqemu-arm.dll', 'dllSha256')]:
        if sha((reference / name).read_bytes()) != baseline[key]:
            raise ValueError('host-audio baseline identity changed')
    old_inventory = json.loads((reference / 'inventory.json').read_text())
    if sha((reference / 'inventory.json').read_bytes()) != baseline['inventorySha256']:
        raise ValueError('host-audio baseline inventory changed')
    if not REMOVED <= old_inventory['sources'].keys() or REMOVED & inventory['sources'].keys():
        raise ValueError('host-audio source exclusion not proven')
    removed_sources = old_inventory['sources'].keys() - inventory['sources'].keys()
    if removed_sources != REMOVED | {'@build/trace/trace-audio.c'} or inventory['sources'].keys() - old_inventory['sources'].keys() != {'audio/lqemu-no-host-audio.c'}:
        raise ValueError('host-audio source delta contains unrelated changes')
    removed_headers = {'audio/audio_int.h', 'audio/audio_template.h',
                       'audio/audio_win_int.h', 'audio/dsound_template.h',
                       'audio/mixeng.h', 'audio/mixeng_template.h',
                       'audio/rate_template.h', 'audio/trace.h'}
    if old_inventory['includes'].keys() - inventory['includes'].keys() != removed_headers or inventory['includes'].keys() - old_inventory['includes'].keys():
        raise ValueError('host-audio header delta contains unrelated changes')
    for section in ('sources', 'includes'):
        for name in old_inventory[section].keys() & inventory[section].keys():
            if old_inventory[section][name]['sha256'] != inventory[section][name]['sha256']:
                raise ValueError('host-audio changed an unrelated retained input: ' + name)
    own = inventory['sources']['audio/lqemu-no-host-audio.c']
    if own['sha256'] != sha(Path(__file__).with_name('no-host-audio.c').read_bytes()) or own['spdx'] != ['GPL-3.0-or-later'] or own['historical_contributions_clause'] or len(own['objects']) != 1:
        raise ValueError('host-audio frontier provenance differs')
    if inventory['inputs_newer_than_object'] or inventory['extra_objects_without_depfiles']:
        raise ValueError('host-audio producer has stale or unresolved compilation')
    # Every changed build file is a controlled projection of the preserved
    # baseline, not an arbitrary edit made directly in the QEMU checkout.
    from stage_mcu_host_audio import project
    outputs, inputs = {}, []
    project(lambda name: (reference / name).read_text(), outputs, inputs)
    for name, payload in outputs.items():
        if (args.source / name).read_bytes() != payload:
            raise ValueError('host-audio projection differs: ' + name)

    def symbols(path):
        result = subprocess.run(['nm', '--defined-only', str(path)], check=True,
                                capture_output=True, text=True)
        return {line.split()[-1] for line in result.stdout.splitlines() if line.split()}

    if not PRIVATE <= symbols(reference / 'lqemu-arm.dll'):
        raise ValueError('host-audio baseline private symbols missing')
    for path in (args.exe, args.dll):
        defined = symbols(path)
        if PRIVATE & defined or not FRONTIER <= defined:
            raise ValueError('host-audio symbol exclusion failed')
    report = json.loads(args.host_audio_contracts.read_text())
    if not report['passed'] or report['fixtureSha256'] != sha(Path(__file__).with_name('test_host_audio.py').read_bytes()):
        raise ValueError('host-audio fixture failed or changed')
    if len(report['runs']) != 2 or [run['producer'] for run in report['runs']] != ['reference', 'candidate']:
        raise ValueError('host-audio runtime producer coverage differs')
    sequence = ['qmp_capabilities', 'query-status', 'query-named-block-nodes',
                'query-audiodevs', 'qom-set', 'query-audiodevs', 'qom-set',
                'query-status', 'query-named-block-nodes', 'quit']
    for run in report['runs']:
        producer = baseline if run['producer'] == 'reference' else identity
        if any(run[key] != producer[key] for key in ('exeSha256', 'dllSha256')):
            raise ValueError('host-audio runtime identity differs')
        if [request['execute'] for request in run['requests']] != sequence or len(run['replies']) != len(sequence):
            raise ValueError('host-audio QMP coverage differs')
        for index, (request, reply) in enumerate(zip(run['requests'], run['replies'])):
            if request['id'] != index or reply.get('id') != index:
                raise ValueError('host-audio QMP response identity differs')
            if request['execute'] == 'query-audiodevs':
                value = reply.get('return')
                if run['producer'] == 'candidate':
                    if value != []:
                        raise ValueError('host-audio candidate created a backend')
                elif not isinstance(value, list) or len(value) != 1 or value[0]['id'] != 'host_audio_probe' or value[0]['driver'] != 'none':
                    raise ValueError('host-audio reference backend not observed')
            elif request['execute'] == 'qom-set':
                if request.get('arguments') != {'path': '/machine', 'property': 'audiodev', 'value': 'missing_host_audio_probe'} or reply.get('error', {}).get('desc') != 'QOM control is unavailable in the LQEMU MCU library profile':
                    raise ValueError('existing QOM exclusion changed')
            elif 'return' not in reply:
                raise ValueError('host-audio unrelated QMP request failed')
        if run['statusBefore'] != run['statusAfter'] or run['statusBefore']['status'] != 'prelaunch' or run['nodesBefore'] != run['nodesAfter']:
            raise ValueError('host-audio requests changed runtime state')
        if run['replies'][1].get('return') != run['statusBefore'] or run['replies'][7].get('return') != run['statusAfter'] or run['replies'][2].get('return') != run['nodesBefore'] or run['replies'][8].get('return') != run['nodesAfter']:
            raise ValueError('host-audio state summary differs from actual replies')
    cases = ['none', 'wav', 'dsound', 'audio-default', 'audio-model', 'machine-property']
    if [case['case'] for case in report['startup']] != cases or len(report['help']) != 2:
        raise ValueError('host-audio startup/help coverage differs')
    expected_args = [['-audiodev', 'none,id=probe'], None,
                     ['-audiodev', 'dsound,id=probe'], ['-audio', 'none'],
                     ['-audio', 'none,model=ac97'],
                     ['-M', 'stm32f405-simul,audiodev=probe']]
    for index, case in enumerate(report['startup']):
        command = case['command']
        if Path(command[0]).resolve() != args.exe.resolve():
            raise ValueError('host-audio startup executable differs')
        if index == 1:
            if command[-2] != '-audiodev' or not command[-1].startswith('wav,id=probe,path=') or not command[-1].endswith('/must-not-exist.wav'):
                raise ValueError('host-audio WAV startup request differs')
        elif command[-2:] != expected_args[index]:
            raise ValueError('host-audio startup request differs')
        expected = "Property 'stm32f405-simul-machine.audiodev' not found" if index == 5 else MESSAGE
        if case['returncode'] == 0 or expected not in case['stderr'] or case['waveFileExists']:
            raise ValueError('host-audio startup was admitted')
    for case, extra in zip(report['help'], [['-audio', 'help'], ['-audio', 'none,model=help']]):
        if Path(case['command'][0]).resolve() != args.exe.resolve() or case['command'][1:] != extra or case['returncode'] != 0 or MESSAGE not in case['stdout']:
            raise ValueError('host-audio help differs')
    return {'hostAudioExcluded': True, 'hostAudioSourcesExcluded': len(REMOVED),
            'hostAudioGeneratedTraceExcluded': True, 'hostAudioPrivateHeadersExcluded': 8,
            'hostAudioRetainedInputHashesUnchanged': True,
            'hostAudioPrivateSymbolsExcluded': len(PRIVATE),
            'hostAudioStartupRefusals': 5, 'hostAudioHelpPaths': 2,
            'hostAudioQmpQueries': 2, 'hostAudioReferenceBackendObserved': True,
            'hostAudioInternalPropertyHelpersExercised': False,
            'hostAudioContractsSha256': sha(args.host_audio_contracts.read_bytes())}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'inventory', 'exe', 'dll', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    for name in ('contracts', 'reference-dir', 'reference-acceptance'):
        parser.add_argument('--host-audio-' + name, type=Path, required=True)
    args = parser.parse_args()
    identity = {'exeSha256': sha(args.exe.read_bytes()), 'dllSha256': sha(args.dll.read_bytes())}
    evidence = verify(args, json.loads(args.inventory.read_text()), identity)
    evidence.update(passed=True, **identity,
                    inventorySha256=sha(args.inventory.read_bytes()),
                    scope='host-audio component exclusion; composed runtime acceptance remains separate')
    args.output.write_text(json.dumps(evidence, indent=2) + '\n')
