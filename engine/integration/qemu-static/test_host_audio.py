#!/usr/bin/env python3
"""Exercise host-audio exclusion against the actual preceding QEMU producer.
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

MESSAGE = "Host audio is unavailable in the LQEMU MCU library profile"


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def qmp_run(exe, explicit):
    common = [str(exe), '-M', 'stm32f405-simul', '-S', '-nodefaults',
              '-display', 'none', '-serial', 'null', '-monitor', 'none']
    if explicit:
        common += ['-audiodev', 'none,id=host_audio_probe']
    with socket.socket() as reservation:
        reservation.bind(('127.0.0.1', 0))
        port = reservation.getsockname()[1]
    requests, replies = [], []
    with tempfile.TemporaryFile() as log:
        process = subprocess.Popen(common + ['-qmp',
            f'tcp:127.0.0.1:{port},server=on,wait=off'], stdout=log, stderr=log)
        try:
            deadline = time.monotonic() + 10
            while True:
                try:
                    connection = socket.create_connection(('127.0.0.1', port), timeout=2)
                    break
                except OSError:
                    if process.poll() is not None or time.monotonic() > deadline:
                        raise
                    time.sleep(.02)
            with connection:
                connection.settimeout(5)
                with connection.makefile('rb') as reader:
                    if 'QMP' not in json.loads(reader.readline()):
                        raise ValueError('missing QMP greeting')

                    def command(name, arguments=None):
                        request = {'execute': name, 'id': len(requests)}
                        if arguments is not None:
                            request['arguments'] = arguments
                        requests.append(request)
                        connection.sendall((json.dumps(request) + '\n').encode())
                        while True:
                            row = json.loads(reader.readline())
                            if row.get('id') == request['id']:
                                replies.append(row)
                                return row

                    if command('qmp_capabilities').get('return') != {}:
                        raise ValueError('capabilities failed')
                    before = command('query-status')['return']
                    nodes_before = command('query-named-block-nodes')['return']
                    for _ in range(2):
                        devices = command('query-audiodevs')['return']
                        if explicit:
                            if len(devices) != 1 or devices[0]['id'] != 'host_audio_probe' or devices[0]['driver'] != 'none':
                                raise ValueError('reference did not expose real audio backend')
                        elif devices != []:
                            raise ValueError('default unexpectedly has host audio devices')
                        reply = command('qom-set', {'path': '/machine', 'property': 'audiodev',
                                                    'value': 'missing_host_audio_probe'})
                        if 'error' not in reply:
                            raise ValueError('missing audio backend was admitted')
                        if reply['error']['desc'] != 'QOM control is unavailable in the LQEMU MCU library profile':
                            raise ValueError('existing QOM refusal changed: ' + str(reply))
                    after = command('query-status')['return']
                    nodes_after = command('query-named-block-nodes')['return']
                    if before != after or before['status'] != 'prelaunch' or nodes_before != nodes_after:
                        raise ValueError('audio requests changed CPU/block state')
                    command('quit')
            if process.wait(timeout=10) != 0:
                raise ValueError('QEMU did not exit successfully')
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=5)
        log.seek(0)
        output = log.read().decode(errors='replace')
    return {'command': common, 'requests': requests, 'replies': replies,
            'statusBefore': before, 'statusAfter': after,
            'nodesBefore': nodes_before, 'nodesAfter': nodes_after, 'output': output}


def test(reference, candidate):
    runs = []
    for label, exe in [('reference', reference), ('candidate', candidate)]:
        run = qmp_run(exe, label == 'reference')
        run.update(producer=label, exeSha256=sha(exe),
                   dllSha256=sha(exe.with_name('lqemu-arm.dll')))
        runs.append(run)
    startup = []
    with tempfile.TemporaryDirectory(prefix='lqemu-host-audio-') as temporary:
        wave = Path(temporary) / 'must-not-exist.wav'
        cases = [
            ('none', ['-audiodev', 'none,id=probe']),
            ('wav', ['-audiodev', 'wav,id=probe,path=' + wave.as_posix()]),
            ('dsound', ['-audiodev', 'dsound,id=probe']),
            ('audio-default', ['-audio', 'none']),
            ('audio-model', ['-audio', 'none,model=ac97']),
            ('machine-property', ['-M', 'stm32f405-simul,audiodev=probe']),
        ]
        for name, extra in cases:
            command = [str(candidate), '-M', 'stm32f405-simul', '-S', '-nodefaults',
                       '-display', 'none', '-serial', 'null', '-monitor', 'none'] + extra
            result = subprocess.run(command, capture_output=True, text=True, timeout=10)
            expected = "Property 'stm32f405-simul-machine.audiodev' not found" if name == 'machine-property' else MESSAGE
            if result.returncode == 0 or expected not in result.stderr or wave.exists():
                raise ValueError('startup audio service was not rejected: ' + name + ': ' + result.stderr)
            startup.append({'case': name, 'command': command, 'returncode': result.returncode,
                            'stdout': result.stdout, 'stderr': result.stderr,
                            'waveFileExists': wave.exists(), 'expectedDiagnostic': expected})
    helps = []
    for extra in (['-audio', 'help'], ['-audio', 'none,model=help']):
        command = [str(candidate), *extra]
        result = subprocess.run(command, capture_output=True, text=True, timeout=10)
        if result.returncode != 0 or MESSAGE not in result.stdout:
            raise ValueError('audio help does not describe unavailable service')
        helps.append({'command': command, 'returncode': result.returncode,
                      'stdout': result.stdout, 'stderr': result.stderr})
    return {'passed': True, 'fixtureSha256': sha(Path(__file__)), 'runs': runs,
            'startup': startup, 'help': helps,
            'scope': 'real old none backend; candidate empty QMP list, five host-audio startup refusals, unchanged QOM refusal and absent STM32 machine property, two help paths; internal audio property helpers and MCU I2S/DMA are not exercised'}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('reference', 'candidate', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    args.output.write_text(json.dumps(test(args.reference.resolve(), args.candidate.resolve()),
                                    indent=2) + '\n', encoding='utf-8')
